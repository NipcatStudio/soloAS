// Copyright Cuviss Studio. All Rights Reserved.
#include "Editor/SoloASCopyProperties.h"

#include "Compat/SoloASRuntimeCompat.h"
#include "Misc/ScopeExit.h"
#include "Serialization/ArchiveReplaceObjectRef.h"
#include "SoloASEngineCompat.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/PropertyOptional.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectHash.h"

#if SOLOAS_UE_BEFORE(5, 5)
#include "Engine/Blueprint.h"
#include "HAL/IConsoleManager.h"
#include "Serialization/ArchiveReplaceOrClearExternalReferences.h"
#include "Misc/Optional.h"
#endif
// SOLOAS-COMPAT-END

#if WITH_EDITOR && !IS_MONOLITHIC && (PLATFORM_WINDOWS || PLATFORM_MAC)
namespace SoloASBridge::Private
{
void CopyPropertiesForUnrelatedObjectsOriginal(UObject*, UObject*, UEngine::FCopyPropertiesForUnrelatedObjectsParams);
}
#endif

namespace
{
// UE 的 PreCreateSubObjectsForReinstantiation 与 FFindInstancedReferenceSubobjectHelper::Duplicate 仅遍历静态 Struct->RefLink，
// 无法进入动态负载 FInstancedStruct，导致其中的内联子对象在蓝图重编译与 CPFUO 时未复制而被外部引用清理置空。
// UE's PreCreateSubObjectsForReinstantiation and FFindInstancedReferenceSubobjectHelper::Duplicate only walk static Struct->RefLink,
// skipping dynamic FInstancedStruct payloads so inline subobjects inside them are missed and cleared during Blueprint recompile and CPFUO.
void DuplicateStructHiddenInlineSubobjects(UObject* OldHost, UObject* NewHost,
    TMap<UObject*, UObject*>& HiddenMappings, const TMap<UObject*, UObject*>* ExistingMappings,
    const TMap<UClass*, UClass*>* ClassMappings);

void DuplicateInstancedStructSubobjectsInStruct(const UStruct* Struct, const void* StructData,
    bool bInsideInstancedStruct, UObject* OldHost, UObject* NewHost,
    TMap<UObject*, UObject*>& HiddenMappings, const TMap<UObject*, UObject*>* ExistingMappings,
    const TMap<UClass*, UClass*>* ClassMappings);

void DuplicateInstancedStructSubobjectsInValue(const FProperty* Property, const void* ValuePtr,
    bool bInsideInstancedStruct, UObject* OldHost, UObject* NewHost,
    TMap<UObject*, UObject*>& HiddenMappings, const TMap<UObject*, UObject*>* ExistingMappings,
    const TMap<UClass*, UClass*>* ClassMappings)
{
    if (!Property || !ValuePtr || Property->HasAnyPropertyFlags(CPF_Transient))
        return;

    if (const FStructProperty* StructProp = CastField<FStructProperty>(Property))
    {
        if (StructProp->Struct == FInstancedStruct::StaticStruct())
        {
            const FInstancedStruct* InstancedStruct = static_cast<const FInstancedStruct*>(ValuePtr);
            if (InstancedStruct && InstancedStruct->GetScriptStruct() && InstancedStruct->GetMemory())
            {
                DuplicateInstancedStructSubobjectsInStruct(InstancedStruct->GetScriptStruct(),
                    InstancedStruct->GetMemory(), true, OldHost, NewHost,
                    HiddenMappings, ExistingMappings, ClassMappings);
            }
        }
        else if (StructProp->Struct)
        {
            DuplicateInstancedStructSubobjectsInStruct(StructProp->Struct, ValuePtr,
                bInsideInstancedStruct, OldHost, NewHost,
                HiddenMappings, ExistingMappings, ClassMappings);
        }
    }
    else if (const FArrayProperty* ArrayProp = CastField<FArrayProperty>(Property))
    {
        FScriptArrayHelper Helper(ArrayProp, ValuePtr);
        for (int32 Index = 0, Num = Helper.Num(); Index < Num; ++Index)
        {
            DuplicateInstancedStructSubobjectsInValue(ArrayProp->Inner, Helper.GetRawPtr(Index),
                bInsideInstancedStruct, OldHost, NewHost,
                HiddenMappings, ExistingMappings, ClassMappings);
        }
    }
    else if (const FSetProperty* SetProp = CastField<FSetProperty>(Property))
    {
        FScriptSetHelper Helper(SetProp, ValuePtr);
        for (FScriptSetHelper::FIterator It(Helper); It; ++It)
        {
            DuplicateInstancedStructSubobjectsInValue(SetProp->ElementProp, Helper.GetElementPtr(It),
                bInsideInstancedStruct, OldHost, NewHost,
                HiddenMappings, ExistingMappings, ClassMappings);
        }
    }
    else if (const FMapProperty* MapProp = CastField<FMapProperty>(Property))
    {
        FScriptMapHelper Helper(MapProp, ValuePtr);
        for (FScriptMapHelper::FIterator It(Helper); It; ++It)
        {
            DuplicateInstancedStructSubobjectsInValue(MapProp->KeyProp, Helper.GetKeyPtr(It),
                bInsideInstancedStruct, OldHost, NewHost,
                HiddenMappings, ExistingMappings, ClassMappings);
            DuplicateInstancedStructSubobjectsInValue(MapProp->ValueProp, Helper.GetValuePtr(It),
                bInsideInstancedStruct, OldHost, NewHost,
                HiddenMappings, ExistingMappings, ClassMappings);
        }
    }
    else if (const FOptionalProperty* OptionalProp = CastField<FOptionalProperty>(Property))
    {
        if (const void* InnerPtr = OptionalProp->GetValuePointerForReadIfSet(ValuePtr))
        {
            DuplicateInstancedStructSubobjectsInValue(OptionalProp->GetValueProperty(), InnerPtr,
                bInsideInstancedStruct, OldHost, NewHost,
                HiddenMappings, ExistingMappings, ClassMappings);
        }
    }
    else if (bInsideInstancedStruct)
    {
        const FObjectProperty* ObjectProp = CastField<FObjectProperty>(Property);
        if (!ObjectProp || !ObjectProp->HasAnyPropertyFlags(CPF_InstancedReference | CPF_PersistentInstance))
            return;

        UObject* Obj = ObjectProp->GetObjectPropertyValue(ValuePtr);
        if (!Obj || Obj->GetOuter() != OldHost || Obj->HasAnyFlags(RF_DefaultSubObject)
            || HiddenMappings.Contains(Obj) || (ExistingMappings && ExistingMappings->Contains(Obj)))
        {
            return;
        }

        UClass* TargetClass = Obj->GetClass();
        if (ClassMappings)
        {
            if (UClass* const* MappedClass = ClassMappings->Find(TargetClass))
            {
                if (*MappedClass)
                    TargetClass = *MappedClass;
            }
        }

        UObject* TargetSubobject = nullptr;
        if (UObject* ExistingObject = StaticFindObjectFast(UObject::StaticClass(), NewHost, Obj->GetFName()))
        {
            if (ExistingObject->GetClass() == TargetClass && !ExistingObject->HasAnyFlags(RF_DefaultSubObject))
            {
                TargetSubobject = ExistingObject;
                UEngine::FCopyPropertiesForUnrelatedObjectsParams SubParams;
                SubParams.bDoDelta = true;
                SubParams.bClearReferences = false;
                SubParams.bNotifyObjectReplacement = false;
                SubParams.OptionalOldToNewClassMappings = ClassMappings;
#if WITH_EDITOR && !IS_MONOLITHIC && (PLATFORM_WINDOWS || PLATFORM_MAC)
                SoloASBridge::Private::CopyPropertiesForUnrelatedObjectsOriginal(Obj, TargetSubobject, SubParams);
#else
                UEngine::CopyPropertiesForUnrelatedObjects(Obj, TargetSubobject, SubParams);
#endif
            }
            else if (!ExistingObject->HasAnyFlags(RF_DefaultSubObject))
            {
                ExistingObject->Rename(nullptr, GetTransientPackage(),
                    REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional);
            }
        }

        if (!TargetSubobject)
        {
            if (TargetClass != Obj->GetClass())
            {
                TargetSubobject = NewObject<UObject>(NewHost, TargetClass, Obj->GetFName(), Obj->GetFlags() & RF_PropagateToSubObjects);
                UEngine::FCopyPropertiesForUnrelatedObjectsParams SubParams;
                SubParams.bDoDelta = false;
                SubParams.bClearReferences = false;
#if WITH_EDITOR && !IS_MONOLITHIC && (PLATFORM_WINDOWS || PLATFORM_MAC)
                SoloASBridge::Private::CopyPropertiesForUnrelatedObjectsOriginal(Obj, TargetSubobject, SubParams);
#else
                UEngine::CopyPropertiesForUnrelatedObjects(Obj, TargetSubobject, SubParams);
#endif
            }
            else
            {
                TargetSubobject = StaticDuplicateObject(Obj, NewHost, Obj->GetFName());
            }
        }

        if (TargetSubobject)
        {
            HiddenMappings.Add(Obj, TargetSubobject);
            DuplicateStructHiddenInlineSubobjects(Obj, TargetSubobject, HiddenMappings, ExistingMappings, ClassMappings);
        }
    }
}

void DuplicateInstancedStructSubobjectsInStruct(const UStruct* Struct, const void* StructData,
    bool bInsideInstancedStruct, UObject* OldHost, UObject* NewHost,
    TMap<UObject*, UObject*>& HiddenMappings, const TMap<UObject*, UObject*>* ExistingMappings,
    const TMap<UClass*, UClass*>* ClassMappings)
{
    if (!Struct || !StructData)
        return;

    for (TFieldIterator<FProperty> It(Struct, EFieldIteratorFlags::IncludeSuper); It; ++It)
    {
        const FProperty* Prop = *It;
        if (!Prop || Prop->HasAnyPropertyFlags(CPF_Transient))
            continue;
        if (!bInsideInstancedStruct
            && !CastField<FStructProperty>(Prop)
            && !CastField<FArrayProperty>(Prop)
            && !CastField<FSetProperty>(Prop)
            && !CastField<FMapProperty>(Prop)
            && !CastField<FOptionalProperty>(Prop))
        {
            continue;
        }

        for (int32 StaticIndex = 0; StaticIndex < Prop->ArrayDim; ++StaticIndex)
        {
            const void* ElemPtr = Prop->ContainerPtrToValuePtr<void>(StructData, StaticIndex);
            DuplicateInstancedStructSubobjectsInValue(Prop, ElemPtr, bInsideInstancedStruct,
                OldHost, NewHost, HiddenMappings, ExistingMappings, ClassMappings);
        }
    }
}

void DuplicateStructHiddenInlineSubobjects(UObject* OldHost, UObject* NewHost,
    TMap<UObject*, UObject*>& HiddenMappings, const TMap<UObject*, UObject*>* ExistingMappings,
    const TMap<UClass*, UClass*>* ClassMappings)
{
    if (!OldHost || !NewHost || OldHost->HasAnyFlags(RF_NeedLoad) || NewHost->HasAnyFlags(RF_NeedLoad))
        return;

    DuplicateInstancedStructSubobjectsInStruct(OldHost->GetClass(), OldHost, false,
        OldHost, NewHost, HiddenMappings, ExistingMappings, ClassMappings);
}

void CollectHostAndDefaultSubobjectHiddenMappings(UObject* OldObject, UObject* NewObject,
    TMap<UObject*, UObject*>& HiddenMappings, const TMap<UObject*, UObject*>* ExistingMappings,
    const TMap<UClass*, UClass*>* ClassMappings)
{
    DuplicateStructHiddenInlineSubobjects(OldObject, NewObject, HiddenMappings, ExistingMappings, ClassMappings);
    TArray<UObject*> DirectChildren;
    SoloASBridge::Compat::GetDirectObjects(OldObject, DirectChildren);
    for (UObject* OldChild : DirectChildren)
    {
        if (!OldChild)
            continue;
        UObject* NewChild = ExistingMappings ? ExistingMappings->FindRef(OldChild) : nullptr;
        if (!NewChild && (OldChild->IsDefaultSubobject() || OldChild->HasAnyFlags(RF_DefaultSubObject)))
            NewChild = StaticFindObjectFast(UObject::StaticClass(), NewObject, OldChild->GetFName());
        if (NewChild)
            DuplicateStructHiddenInlineSubobjects(OldChild, NewChild, HiddenMappings, ExistingMappings, ClassMappings);
    }
}
}

void SoloAS::CopyPropertiesForUnrelatedObjectsWithArchetypePolicy(UObject* OldObject, UObject* NewObject,
    UEngine::FCopyPropertiesForUnrelatedObjectsParams Params)
{
    check(OldObject && NewObject);
    UObject* OldArchetype = OldObject->GetArchetype();
// SOLOAS-COMPAT-BEGIN(<5.5) CS.Bridge.UE54.AsyncCopyArchetypeLifetime [test: SoloAS.AsyncDefaultCallableReopen]
#if SOLOAS_UE_BEFORE(5, 5)
    TOptional<FGCScopeGuard> AsyncGCGuard;
    if (!IsInGameThread()) AsyncGCGuard.Emplace();
    UObject* const NewArchetype = NewObject->GetArchetype();
    TStrongObjectPtr<UObject> NewArchetypeGuard(IsInGameThread() ? NewArchetype : nullptr);
#else
    TStrongObjectPtr<UObject> NewArchetypeGuard(NewObject->GetArchetype());
    UObject* const NewArchetype = NewArchetypeGuard.Get();
#endif
// SOLOAS-COMPAT-END
    TMap<UObject*, UObject*> LocalMappings;
    TMap<UObject*, UObject*>* Mappings = Params.OptionalReplacementMappings;
    bool bInserted = false;
    if (OldArchetype && NewArchetype && OldArchetype != NewArchetype
        && OldArchetype->HasAnyFlags(RF_ClassDefaultObject) != NewArchetype->HasAnyFlags(RF_ClassDefaultObject))
    {
        if (!Mappings) Mappings = &LocalMappings;
        // Engine FindKey(NewArchetype) suppresses its implicit archetype pair.
        // Preserve any preexisting key and any caller-provided target pairing.
        if (!Mappings->Contains(NewArchetype) && !Mappings->FindKey(NewArchetype))
        {
            Mappings->Add(NewArchetype, NewArchetype);
            bInserted = true;
        }
        Params.OptionalReplacementMappings = Mappings;
    }
    ON_SCOPE_EXIT
    {
        if (bInserted && Mappings->FindRef(NewArchetype) == NewArchetype)
            Mappings->Remove(NewArchetype);
    };
// SOLOAS-COMPAT-BEGIN(<5.5) CS.Bridge.UE54.CopyArchetypePolicy [test: SoloAS.CopyPropertiesArchetypePolicy]
#if SOLOAS_UE_BEFORE(5, 5)
    const bool bSuppressArchetype = OldArchetype && NewArchetype && OldArchetype != NewArchetype
        && OldArchetype->HasAnyFlags(RF_ClassDefaultObject) != NewArchetype->HasAnyFlags(RF_ClassDefaultObject);
    if (bSuppressArchetype || (Mappings && Mappings->FindKey(NewArchetype)))
    {
        const bool bClear = Params.bClearReferences;
        const bool bNotify = Params.bNotifyObjectReplacement;
        TMap<UObject*, UObject*> ReplacementMap;
        ReplacementMap.Add(OldObject, NewObject);
        if (OldObject->GetClass() != NewObject->GetClass())
        {
            if (Params.bReplaceObjectClassReferences)
                ReplacementMap.Add(OldObject->GetClass(), NewObject->GetClass());
            ReplacementMap.Add(OldObject->GetClass()->GetDefaultObject(), NewObject->GetClass()->GetDefaultObject());
        }
        if (!Params.OptionalReplacementMappings)
        {
            LocalMappings = ReplacementMap;
            Params.OptionalReplacementMappings = &LocalMappings;
        }
        Params.bClearReferences = false;
        Params.bNotifyObjectReplacement = false;
#if WITH_EDITOR && !IS_MONOLITHIC && (PLATFORM_WINDOWS || PLATFORM_MAC)
        SoloASBridge::Private::CopyPropertiesForUnrelatedObjectsOriginal(OldObject, NewObject, Params);
#else
        UEngine::CopyPropertiesForUnrelatedObjects(OldObject, NewObject, Params);
#endif
        TArray<UObject*> OldChildren;
        GetObjectsWithOuter(OldObject, OldChildren, true, RF_NoFlags, EInternalObjectFlags::Garbage);
        for (UObject* OldChild : OldChildren)
        {
            if (UObject* const* Mapped = Params.OptionalReplacementMappings->Find(OldChild))
                ReplacementMap.Add(OldChild, *Mapped);
            else
                ReplacementMap.Add(OldChild, nullptr);
        }
        const IConsoleVariable* Aggressive = IConsoleManager::Get().FindConsoleVariable(TEXT("cpfuo.UseAggressiveReferenceReplacment"));
        if (Aggressive && Aggressive->GetBool())
        {
            for (const auto& Pair : *Params.OptionalReplacementMappings)
            {
                if (!Pair.Key || !Pair.Value || !Pair.Key->IsIn(OldObject)) continue;
                if (UClass* Parent = OldObject->GetClass()->GetSuperClass())
                {
                    if (UObject* Default = Parent->GetDefaultSubobjectByName(Pair.Value->GetFName()))
                        ReplacementMap.Add(Default, Pair.Value);
#if WITH_EDITOR
                    if (UBlueprint* Blueprint = Cast<UBlueprint>(Parent->ClassGeneratedBy))
                        if (Blueprint->SkeletonGeneratedClass)
                            if (UObject* Default = Blueprint->SkeletonGeneratedClass->GetDefaultSubobjectByName(Pair.Value->GetFName()))
                                ReplacementMap.Add(Default, Pair.Value);
#endif
                }
            }
        }
        if (bClear)
        {
            TArray<UObject*> Targets;
            Targets.Add(NewObject);
            GetObjectsWithOuter(NewObject, Targets, true);
            for (UObject* Target : Targets)
            {
                if (Target != NewObject && !Target->IsDefaultSubobject() && !Target->HasAnyFlags(RF_DefaultSubObject)
                    && !Params.OptionalReplacementMappings->FindKey(Target)) continue;
                FArchiveReplaceObjectRef<UObject> Optional(Target, *Params.OptionalReplacementMappings);
                FArchiveReplaceOrClearExternalReferences<UObject> Replace(Target, ReplacementMap, NewObject->GetOutermost());
            }
        }
        if (bNotify && GEngine && !OldObject->HasAnyInternalFlags(EInternalObjectFlags::Async | EInternalObjectFlags::AsyncLoading))
            GEngine->NotifyToolsOfObjectReplacement(ReplacementMap);
        return;
    }
#endif
// SOLOAS-COMPAT-END
    TMap<UObject*, UObject*> HiddenSubobjectMappings;
    CollectHostAndDefaultSubobjectHiddenMappings(
        OldObject, NewObject, HiddenSubobjectMappings, Mappings, Params.OptionalOldToNewClassMappings);
    if (!HiddenSubobjectMappings.IsEmpty())
    {
        if (!Mappings)
        {
            Mappings = &LocalMappings;
            Params.OptionalReplacementMappings = Mappings;
            Mappings->Add(OldObject, NewObject);
            if (OldArchetype != NewArchetype && !Mappings->FindKey(NewArchetype))
                Mappings->Add(OldArchetype, NewArchetype);
            if (OldObject->GetClass() != NewObject->GetClass())
            {
                if (Params.bReplaceObjectClassReferences)
                    Mappings->Add(OldObject->GetClass(), NewObject->GetClass());
                Mappings->Add(OldObject->GetClass()->GetDefaultObject(), NewObject->GetClass()->GetDefaultObject());
            }
        }
        for (const TPair<UObject*, UObject*>& Pair : HiddenSubobjectMappings)
            Mappings->Add(Pair.Key, Pair.Value);
    }
#if WITH_EDITOR && !IS_MONOLITHIC && (PLATFORM_WINDOWS || PLATFORM_MAC)
    SoloASBridge::Private::CopyPropertiesForUnrelatedObjectsOriginal(OldObject, NewObject, Params);
#else
    UEngine::CopyPropertiesForUnrelatedObjects(OldObject, NewObject, Params);
#endif
    if (!HiddenSubobjectMappings.IsEmpty())
    {
        if (!Params.bClearReferences)
            FArchiveReplaceObjectRef<UObject> ReplaceHost(NewObject, *Mappings);
        for (const TPair<UObject*, UObject*>& Pair : HiddenSubobjectMappings)
            if (Pair.Value)
                FArchiveReplaceObjectRef<UObject> ReplaceSubobject(Pair.Value, *Mappings);
    }
}
