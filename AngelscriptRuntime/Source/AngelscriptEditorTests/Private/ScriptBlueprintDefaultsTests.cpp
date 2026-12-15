// SPDX-License-Identifier: MIT
#include "ScriptBlueprintDefaultsTests.h"

#include "AngelscriptManager.h"
#if WITH_DEV_AUTOMATION_TESTS && AS_CAN_HOTRELOAD
#include "AngelscriptCoreExtensionPoints.h"
#include "ClassGenerator/ASClass.h"
#include "ClassGenerator/ASStruct.h"
#include "Components/SceneComponent.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/InheritableComponentHandler.h"
#include "Engine/Level.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Shared/SoloASScriptBlueprint.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "UnrealEngine.h"

namespace SoloASDefaultsTest
{
using namespace AngelscriptCoreExtensionPoints;

FString Fixture()
{
    FString Source = TEXT(R"AS(UCLASS(EditInlineNew)
class USoloASDefaultsLeaf : UObject
{
    UPROPERTY(EditAnywhere) int Stamp = 11;
}
struct FSoloASDefaultsRow
{
    UPROPERTY(Instanced) USoloASDefaultsLeaf Item;
    UPROPERTY() int Rate = 19;
    UPROPERTY() UObject External;
}
struct FSoloASDefaultsGroup
{
    UPROPERTY() FSoloASDefaultsRow Row;
    UPROPERTY() TArray<FSoloASDefaultsRow> Rows;
}
)AS");
    for (const FString& Base : {FString(TEXT("UObject")), FString(TEXT("UActorComponent")),
        FString(TEXT("USceneComponent")), FString(TEXT("AActor"))})
    {
        const FString Name = Base.Left(1) + TEXT("SoloASDefaults") + Base.Mid(1);
        Source += TEXT("class ") + Name + TEXT(" : ") + Base + TEXT("\n{\n");
        Source += TEXT(R"AS(    UPROPERTY(Instanced) USoloASDefaultsLeaf Single;
    UPROPERTY(Instanced) TArray<USoloASDefaultsLeaf> Items;
    UPROPERTY(Instanced) TSet<USoloASDefaultsLeaf> UniqueItems;
    UPROPERTY(Instanced, Meta = (ForceInlineRow)) TMap<int, USoloASDefaultsLeaf> ById;
    UPROPERTY(Meta = (ForceInlineRow)) TMap<int, FSoloASDefaultsRow> ByRow;
    UPROPERTY() FSoloASDefaultsGroup Group;
    UPROPERTY() FInstancedStruct Payload;
    UPROPERTY() UObject External;
    UPROPERTY() int Amount = 13;
    UPROPERTY() TArray<int> Numbers;
    default Numbers.Add(17);
    default External = AActor;
    default Group.Row.Rate = 31;
)AS");
        if (Base == TEXT("AActor"))
            Source += TEXT("    UPROPERTY(DefaultComponent, RootComponent) USceneComponent FixtureRoot;\n    default bReplicates = true;\n");
        Source += TEXT("}\nclass ") + Name + TEXT("Child : ") + Name + TEXT("\n{\n    default Amount = 23;\n}\n");
    }
    return Source;
}

bool Reload(FAutomationTestBase& Test, FDelegateHandle Client, const FString& Path, bool bDelete)
{
    FExplicitReloadRequest Request;
    Request.RequestId = bDelete ? 2 : 1;
    Request.Files.Add({FPaths::GetCleanFilename(Path), Path, bDelete, {}});
    bool bSuccess = false;
    FString Error;
    const EReloadAdmission Admission = TryExplicitReload(Client, Request, [&](const FReloadResultView& Result)
    {
        bSuccess = Result.Terminal == EReloadTerminal::Committed;
    }, Error);
    return Test.TestTrue(FString::Printf(TEXT("Fixture %s: admission=%d %s"), bDelete ? TEXT("unload") : TEXT("load"),
        int32(Admission), *Error), Admission == EReloadAdmission::Accepted && bSuccess);
}

UClass* ScriptClass(const TCHAR* Name)
{
    auto Desc = FAngelscriptManager::Get().GetClass(Name);
    return Desc.IsValid() ? Desc->Class : nullptr;
}

UBlueprint* Derive(UClass* Parent, bool bUseRegisteredBlueprintType = false)
{
    const FString Id = TEXT("BP_Defaults_") + FGuid::NewGuid().ToString();
    UPackage* Package = CreatePackage(*(TEXT("/Temp/") + Id));
    Package->SetFlags(RF_Transient);
    UClass* BlueprintClass = bUseRegisteredBlueprintType
        ? USoloASScriptBlueprint::StaticClass()
        : UBlueprint::StaticClass();
    UClass* GeneratedClass = bUseRegisteredBlueprintType
        ? USoloASScriptBlueprintGeneratedClass::StaticClass()
        : UBlueprintGeneratedClass::StaticClass();
    UBlueprint* BP = FKismetEditorUtilities::CreateBlueprint(Parent, Package, FName(Id), BPTYPE_Normal,
        BlueprintClass, GeneratedClass);
    if (!BP) return nullptr;
    BP->ClearFlags(RF_Standalone);
    Package->SetDirtyFlag(false);
    return BP->Status == BS_Error || !BP->GeneratedClass ? nullptr : BP;
}

void Recompile(UBlueprint* BP)
{
    FBlueprintEditorUtils::MarkBlueprintAsModified(BP);
    FKismetEditorUtilities::CompileBlueprint(BP, EBlueprintCompileOptions::SkipGarbageCollection);
    BP->GetOutermost()->SetDirtyFlag(false);
}

template<typename PropertyType = FProperty>
PropertyType* PropChecked(const UStruct* Owner, FName Name)
{
    PropertyType* Prop = FindFProperty<PropertyType>(Owner, Name);
    checkf(Prop != nullptr, TEXT("Missing property %s on %s"), *Name.ToString(), *GetNameSafe(Owner));
    return Prop;
}

template<class T>
T* Field(UObject* Host, FName Name)
{
    return PropChecked<FProperty>(Host->GetClass(), Name)->ContainerPtrToValuePtr<T>(Host);
}

UObject* ReadObject(UObject* Host, FName Name)
{
    return PropChecked<FObjectProperty>(Host->GetClass(), Name)->GetObjectPropertyValue_InContainer(Host);
}

void SetObject(UObject* Host, FName Name, UObject* Value)
{
    PropChecked<FObjectProperty>(Host->GetClass(), Name)->SetObjectPropertyValue_InContainer(Host, Value);
}

void Seed(UObject* Host, UClass* Leaf)
{
    auto Make = [&](FName Name, int32 Stamp)
    {
        const EObjectFlags Flags = (Host->IsTemplate() ? RF_ArchetypeObject : RF_NoFlags) | RF_Transactional;
        UObject* Item = NewObject<UObject>(Host, Leaf, Name, Flags);
        *Field<int32>(Item, TEXT("Stamp")) = Stamp;
        return Item;
    };
    SetObject(Host, TEXT("Single"), Make(TEXT("Direct"), 101));
    SetObject(Host, TEXT("External"), nullptr);
    *Field<int32>(Host, TEXT("Amount")) = 0;
    Field<TArray<int32>>(Host, TEXT("Numbers"))->Reset();
    if (AActor* Actor = Cast<AActor>(Host))
    {
        PropChecked<FBoolProperty>(Host->GetClass(), TEXT("bReplicates"))->SetPropertyValue_InContainer(Host, false);
        Actor->CustomTimeDilation = 2.5f;
    }

    auto* Items = Field<TArray<UObject*>>(Host, TEXT("Items"));
    Items->Add(Make(TEXT("First"), 102));
    Items->Add(nullptr);
    UObject* SetItem = Make(TEXT("Unique"), 103);
    FSetProperty* Set = PropChecked<FSetProperty>(Host->GetClass(), TEXT("UniqueItems"));
    FScriptSetHelper(Set, Set->ContainerPtrToValuePtr<void>(Host)).AddElement(&SetItem);
    UObject* MapItem = Make(TEXT("Keyed"), 104);
    FMapProperty* Map = PropChecked<FMapProperty>(Host->GetClass(), TEXT("ById"));
    const int32 Key = 42;
    FScriptMapHelper(Map, Map->ContainerPtrToValuePtr<void>(Host)).AddPair(&Key, &MapItem);

    FStructProperty* Group = PropChecked<FStructProperty>(Host->GetClass(), TEXT("Group"));
    void* GroupData = Group->ContainerPtrToValuePtr<void>(Host);
    FStructProperty* Row = PropChecked<FStructProperty>(Group->Struct, TEXT("Row"));
    FObjectProperty* Item = PropChecked<FObjectProperty>(Row->Struct, TEXT("Item"));
    FObjectProperty* External = PropChecked<FObjectProperty>(Row->Struct, TEXT("External"));
    void* RowData = Row->ContainerPtrToValuePtr<void>(GroupData);
    Item->SetObjectPropertyValue_InContainer(RowData, Make(TEXT("Nested"), 105));
    External->SetObjectPropertyValue_InContainer(RowData, AActor::StaticClass());
    FArrayProperty* Rows = PropChecked<FArrayProperty>(Group->Struct, TEXT("Rows"));
    FScriptArrayHelper Values(Rows, Rows->ContainerPtrToValuePtr<void>(GroupData));
    void* Added = Values.GetRawPtr(Values.AddValue());
    Item->SetObjectPropertyValue_InContainer(Added, Make(TEXT("InArray"), 106));
    FMapProperty* ByRow = PropChecked<FMapProperty>(Host->GetClass(), TEXT("ByRow"));
    FScriptMapHelper(ByRow, ByRow->ContainerPtrToValuePtr<void>(Host)).AddPair(&Key, Added);
    auto* Payload = Field<FInstancedStruct>(Host, TEXT("Payload"));
    Payload->InitializeAs<FSoloASInlinePayload>();
    auto& Data = Payload->GetMutable<FSoloASInlinePayload>();
    Data.Label = TEXT("persistent");
    Data.Child = Make(TEXT("Dynamic"), 107);
}

bool Verify(FAutomationTestBase& Test, UObject* Host, UObject* Template, int32 Stamp, int32 Count)
{
    if (!Test.TestNotNull(TEXT("Constructed host"), Host)) return false;
    const FString Prefix = Host->GetName() + TEXT(": ");
    bool bOK = true;
    auto Check = [&](const TCHAR* What, bool bResult) { bOK &= Test.TestTrue(Prefix + What, bResult); };
    auto CheckItem = [&](const TCHAR* Name, UObject* Item, int32 Expected)
    {
        const bool bValidItem = Item && Item->GetOuter() == Host && Item->GetFName() == FName(Name)
            && *Field<int32>(Item, TEXT("Stamp")) == Expected;
        if (!bValidItem)
        {
            Test.AddError(FString::Printf(TEXT("%s%s (item=%s outer=%s stamp=%d expected=%d)"),
                *Prefix, Name, *GetPathNameSafe(Item), *GetPathNameSafe(Item ? Item->GetOuter() : nullptr),
                Item ? *Field<int32>(Item, TEXT("Stamp")) : -1, Expected));
            bOK = false;
        }
        if (Template && Item)
        {
            UObject* Source = StaticFindObjectFast(nullptr, Template, FName(Name));
            Check(*(FString(Name) + TEXT(" archetype")), Source && Source != Item && Item->GetArchetype() == Source);
        }
    };
    Check(TEXT("explicit null/zero/empty"), !ReadObject(Host, TEXT("External")) && !*Field<int32>(Host, TEXT("Amount"))
        && Field<TArray<int32>>(Host, TEXT("Numbers"))->IsEmpty());
    CheckItem(TEXT("Direct"), ReadObject(Host, TEXT("Single")), Stamp);
    auto& Items = *Field<TArray<UObject*>>(Host, TEXT("Items"));
    Check(TEXT("array shape"), Items.Num() == Count && !Items[1]);
    if (!Items.IsEmpty()) CheckItem(TEXT("First"), Items[0], 102);
    if (Count == 3 && Items.Num() == 3) Check(TEXT("array alias"), Items[2] == ReadObject(Host, TEXT("Single")));
    FSetProperty* Set = PropChecked<FSetProperty>(Host->GetClass(), TEXT("UniqueItems"));
    FScriptSetHelper SetData(Set, Set->ContainerPtrToValuePtr<void>(Host));
    Check(TEXT("set count"), SetData.Num() == 1);
    for (auto It = SetData.CreateIterator(); It; ++It)
        CheckItem(TEXT("Unique"), CastFieldChecked<FObjectProperty>(Set->GetElementProperty())->GetObjectPropertyValue(SetData.GetElementPtr(It)), 103);
    const int32 Key = 42;
    FMapProperty* Map = PropChecked<FMapProperty>(Host->GetClass(), TEXT("ById"));
    const void* Value = FScriptMapHelper(Map, Map->ContainerPtrToValuePtr<void>(Host)).FindValueFromHash(&Key);
    CheckItem(TEXT("Keyed"), Value ? CastFieldChecked<FObjectProperty>(Map->GetValueProperty())->GetObjectPropertyValue(Value) : nullptr, 104);

    FStructProperty* Group = PropChecked<FStructProperty>(Host->GetClass(), TEXT("Group"));
    void* GroupData = Group->ContainerPtrToValuePtr<void>(Host);
    FStructProperty* Row = PropChecked<FStructProperty>(Group->Struct, TEXT("Row"));
    void* RowData = Row->ContainerPtrToValuePtr<void>(GroupData);
    FObjectProperty* Item = PropChecked<FObjectProperty>(Row->Struct, TEXT("Item"));
    CheckItem(TEXT("Nested"), Item->GetObjectPropertyValue_InContainer(RowData), 105);
    Check(TEXT("partial struct override"), PropChecked<FIntProperty>(Row->Struct, TEXT("Rate"))->GetPropertyValue_InContainer(RowData) == 31
        && PropChecked<FObjectProperty>(Row->Struct, TEXT("External"))->GetObjectPropertyValue_InContainer(RowData) == AActor::StaticClass());
    FArrayProperty* Rows = PropChecked<FArrayProperty>(Group->Struct, TEXT("Rows"));
    FScriptArrayHelper Values(Rows, Rows->ContainerPtrToValuePtr<void>(GroupData));
    UObject* Element = Values.Num() == 1 ? Item->GetObjectPropertyValue_InContainer(Values.GetRawPtr(0)) : nullptr;
    CheckItem(TEXT("InArray"), Element, 106);
    FMapProperty* ByRow = PropChecked<FMapProperty>(Host->GetClass(), TEXT("ByRow"));
    const void* Mapped = FScriptMapHelper(ByRow, ByRow->ContainerPtrToValuePtr<void>(Host)).FindValueFromHash(&Key);
    Check(TEXT("map/array alias"), Mapped && Item->GetObjectPropertyValue_InContainer(Mapped) == Element);
    const auto* Payload = Field<FInstancedStruct>(Host, TEXT("Payload"))->GetPtr<FSoloASInlinePayload>();
    Check(TEXT("payload"), Payload && Payload->Label == TEXT("persistent"));
    CheckItem(TEXT("Dynamic"), Payload ? Payload->Child.Get() : nullptr, 107);
    if (AActor* Actor = Cast<AActor>(Host))
    {
        Check(TEXT("native reset and override"), !Actor->GetIsReplicated() && FMath::IsNearlyEqual(Actor->CustomTimeDilation, 2.5f));
        Check(TEXT("default component"), Actor->GetRootComponent() && Actor->GetRootComponent()->GetOuter() == Host
            && Actor->GetRootComponent() == ReadObject(Host, TEXT("FixtureRoot")));
    }
    return bOK;
}

bool Exercise(FAutomationTestBase& Test, UClass* Base, UClass* Leaf, UWorld* World, UClass* SCSClass, bool bUseRegisteredBlueprintType,
    TArray<TStrongObjectPtr<UBlueprint>>& RetainedParents, TArray<TStrongObjectPtr<UBlueprint>>& RetainedChildren)
{
    if (!Test.TestTrue(TEXT("Two script levels"), Base && Cast<UASClass>(Base) && Cast<UASClass>(Base->GetSuperClass()))) return false;
    UObject* Original = Base->GetDefaultObject();
    if (!Test.TestTrue(TEXT("Script defaults before Blueprint override"), *Field<int32>(Original, TEXT("Amount")) == 23
        && ReadObject(Original, TEXT("External")) == AActor::StaticClass() && *Field<TArray<int32>>(Original, TEXT("Numbers")) == TArray<int32>{17})) return false;
    UBlueprint* Parent = Derive(Base, bUseRegisteredBlueprintType);
    if (!Test.TestNotNull(TEXT("First Blueprint"), Parent)) return false;
    RetainedParents.Emplace(Parent);
    if (bUseRegisteredBlueprintType && !Test.TestTrue(TEXT("First Blueprint uses registered script BP carrier"),
        Parent->GetClass() == USoloASScriptBlueprint::StaticClass()
        && Parent->GeneratedClass->GetClass() == USoloASScriptBlueprintGeneratedClass::StaticClass())) return false;
    UBlueprint* BPComp = nullptr;
    USCS_Node* InheritedNode = nullptr;
    if (SCSClass)
    {
        BPComp = Derive(SCSClass, bUseRegisteredBlueprintType);
        if (!Test.TestNotNull(TEXT("SCS Blueprint component class"), BPComp)) return false;
        RetainedParents.Emplace(BPComp);
        Seed(BPComp->GeneratedClass->GetDefaultObject(), Leaf);
        Recompile(BPComp);
        USimpleConstructionScript* ParentSCS = Parent->SimpleConstructionScript;
        if (!Test.TestNotNull(TEXT("Parent Actor SCS"), ParentSCS)) return false;
        InheritedNode = ParentSCS->CreateNode(BPComp->GeneratedClass, TEXT("InheritedBPComponent"));
        ParentSCS->AddNode(InheritedNode);
        *Field<int32>(ReadObject(InheritedNode->ComponentTemplate, TEXT("Single")), TEXT("Stamp")) = 151;
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Parent);
    }
    Seed(Parent->GeneratedClass->GetDefaultObject(), Leaf);
    Recompile(Parent);
    UObject* ParentCDO = Parent->GeneratedClass->GetDefaultObject();
    if (!Verify(Test, ParentCDO, nullptr, 101, 2)) return false;
    if (InheritedNode && !Verify(Test, InheritedNode->ComponentTemplate, BPComp->GeneratedClass->GetDefaultObject(), 151, 2)) return false;
    UBlueprint* Child = Derive(Parent->GeneratedClass, bUseRegisteredBlueprintType);
    if (!Test.TestNotNull(TEXT("Second Blueprint"), Child)) return false;
    RetainedChildren.Emplace(Child);
    if (bUseRegisteredBlueprintType && !Test.TestTrue(TEXT("Second Blueprint uses registered script BP carrier"),
        Child->GetClass() == USoloASScriptBlueprint::StaticClass()
        && Child->GeneratedClass->GetClass() == USoloASScriptBlueprintGeneratedClass::StaticClass())) return false;
    UObject* CDO = Child->GeneratedClass->GetDefaultObject();
    if (!Verify(Test, CDO, ParentCDO, 101, 2)) return false;
    *Field<int32>(ReadObject(CDO, TEXT("Single")), TEXT("Stamp")) = 201;
    Field<TArray<UObject*>>(CDO, TEXT("Items"))->Add(ReadObject(CDO, TEXT("Single")));
    UActorComponent* OverriddenTemplate = nullptr;
    if (SCSClass)
    {
        USimpleConstructionScript* SCS = Child->SimpleConstructionScript;
        if (!Test.TestNotNull(TEXT("Actor SCS"), SCS)) return false;
        USCS_Node* Node = SCS->CreateNode(SCSClass, TEXT("ScriptComponent"));
        SCS->AddNode(Node);
        Seed(Node->ComponentTemplate, Leaf);
        UInheritableComponentHandler* ICH = Child->GetInheritableComponentHandler(true);
        OverriddenTemplate = ICH ? ICH->CreateOverridenComponentTemplate(FComponentKey(InheritedNode)) : nullptr;
        if (!Test.TestNotNull(TEXT("ICH overridden BP component template"), OverriddenTemplate)
            || !Verify(Test, OverriddenTemplate, InheritedNode->ComponentTemplate, 151, 2)) return false;
        *Field<int32>(ReadObject(OverriddenTemplate, TEXT("Single")), TEXT("Stamp")) = 251;
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Child);
    }
    Recompile(Child);
    UClass* Type = Child->GeneratedClass;
    CDO = Type->GetDefaultObject();
    if (!Test.TestTrue(TEXT("Recompiled CDO is current"), Child->Status != BS_Error && CDO->GetClass() == Type
        && !Type->HasAnyClassFlags(CLASS_NewerVersionExists)) || !Verify(Test, CDO, ParentCDO, 201, 3)) return false;
    Test.TestEqual(TEXT("Inherited edit leaves parent unchanged"), *Field<int32>(ReadObject(ParentCDO, TEXT("Single")), TEXT("Stamp")), 101);
    if (InheritedNode)
        Test.TestEqual(TEXT("ICH edit leaves parent SCS template unchanged"), *Field<int32>(ReadObject(InheritedNode->ComponentTemplate, TEXT("Single")), TEXT("Stamp")), 151);
    if (!SCSClass)
    {
        UObject* Instance = NewObject<UObject>(GetTransientPackage(), Type);
        UObject* Other = NewObject<UObject>(GetTransientPackage(), Type);
        if (!Verify(Test, Instance, CDO, 201, 3) || !Verify(Test, Other, CDO, 201, 3)) return false;
        *Field<int32>(ReadObject(Instance, TEXT("Single")), TEXT("Stamp")) = 301;
        UObject* Copy = DuplicateObject(Instance, GetTransientPackage());
        Verify(Test, Copy, CDO, 301, 3);
        Verify(Test, Other, CDO, 201, 3);
        Verify(Test, CDO, ParentCDO, 201, 3);
        UObject* Custom = NewObject<UObject>(GetTransientPackage(), Type, NAME_None, RF_NoFlags, Instance);
        return Verify(Test, Custom, CDO, 301, 3);
    }

    auto FindExactComp = [](AActor* OwnerActor, UClass* ExactClass) -> UActorComponent*
    {
        for (UActorComponent* Comp : OwnerActor->GetComponents())
            if (Comp && Comp->GetClass() == ExactClass) return Comp;
        return nullptr;
    };
    AActor* Placed = World->SpawnActor<AActor>(Type, FTransform::Identity);
    if (!Verify(Test, Placed, CDO, 201, 3)) return false;
    UActorComponent* Attached = FindExactComp(Placed, SCSClass);
    if (!Test.TestNotNull(TEXT("SCS component instance"), Attached) || !Verify(Test, Attached, Attached->GetArchetype(), 101, 2)) return false;
    UActorComponent* AttachedICH = FindExactComp(Placed, BPComp->GeneratedClass);
    if (!Test.TestNotNull(TEXT("ICH BP component instance"), AttachedICH)
        || !Verify(Test, AttachedICH, AttachedICH->GetArchetype(), 251, 2)) return false;
    *Field<int32>(ReadObject(Placed, TEXT("Single")), TEXT("Stamp")) = 401;
    *Field<int32>(ReadObject(Attached, TEXT("Single")), TEXT("Stamp")) = 402;
    *Field<int32>(ReadObject(AttachedICH, TEXT("Single")), TEXT("Stamp")) = 404;
    AActor* PlacedScript = World->SpawnActor<AActor>(Base, FTransform::Identity);
    if (!Test.TestNotNull(TEXT("Placed pure script actor"), PlacedScript)) return false;
    Seed(PlacedScript, Leaf);
    *Field<int32>(ReadObject(PlacedScript, TEXT("Single")), TEXT("Stamp")) = 403;
    AActor* Deferred = World->SpawnActorDeferred<AActor>(Type, FTransform::Identity, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!Verify(Test, Deferred, CDO, 201, 3)) return false;
    Deferred->FinishSpawning(FTransform::Identity);
    Verify(Test, Deferred, CDO, 201, 3);
    FActorSpawnParameters Options;
    Options.Template = Placed;
    Options.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AActor* FromTemplate = World->SpawnActor<AActor>(Type, FTransform::Identity, Options);
    Verify(Test, FromTemplate, CDO, 401, 3);

    const int32 PlayId = bUseRegisteredBlueprintType ? 8 : 7;
    const int32 PrevPlayId = UE::GetPlayInEditorID();
    UE::SetPlayInEditorID(PlayId);
    ON_SCOPE_EXIT { UE::SetPlayInEditorID(PrevPlayId); };
    UPackage* Pkg = CreatePackage(*UWorld::ConvertToPIEPackageName(World->GetOutermost()->GetName(), PlayId));
    Pkg->SetPackageFlags(PKG_PlayInEditor | PKG_NewlyCreated);
    Pkg->SetPIEInstanceID(PlayId);
    Pkg->MarkAsFullyLoaded();
    UWorld* Duplicate = UWorld::GetDuplicatedWorldForPIE(World, Pkg, PlayId);
    if (!Test.TestNotNull(TEXT("PIE world"), Duplicate)) return false;
    ON_SCOPE_EXIT { Duplicate->ClearFlags(RF_Standalone); Duplicate->DestroyWorld(false); Pkg->SetDirtyFlag(false); };
    AActor* PIEActor = FindObjectFast<AActor>(Duplicate->PersistentLevel, Placed->GetFName());
    if (!Verify(Test, PIEActor, CDO, 401, 3)) return false;
    AActor* PIEScriptActor = FindObjectFast<AActor>(Duplicate->PersistentLevel, PlacedScript->GetFName());
    if (!Test.TestTrue(TEXT("PIE pure script actor duplicated with own subobjects"),
        PIEScriptActor && PIEScriptActor != PlacedScript
        && ReadObject(PIEScriptActor, TEXT("Single")) != ReadObject(PlacedScript, TEXT("Single")))
        || !Verify(Test, PIEScriptActor, nullptr, 403, 2)) return false;
    UActorComponent* PIEComponent = FindExactComp(PIEActor, SCSClass);
    UActorComponent* PIEICHComponent = FindExactComp(PIEActor, BPComp->GeneratedClass);
    return Test.TestTrue(TEXT("PIE component remapped"), PIEComponent && PIEComponent != Attached && PIEComponent->GetOwner() == PIEActor)
        && Verify(Test, PIEComponent, PIEComponent->GetArchetype(), 402, 2)
        && Test.TestTrue(TEXT("PIE ICH BP component remapped"), PIEICHComponent && PIEICHComponent != AttachedICH && PIEICHComponent->GetOwner() == PIEActor)
        && Verify(Test, PIEICHComponent, PIEICHComponent->GetArchetype(), 404, 2);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSoloASScriptBlueprintDefaultsTest, "SoloAS.BlueprintDefaults.InstancingMatrix",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSoloASScriptBlueprintDefaultsTest::RunTest(const FString&)
{
    using namespace SoloASDefaultsTest;
    using namespace AngelscriptCoreExtensionPoints;
    if (!TestTrue(TEXT("No PIE or pending script changes"), GEditor && !GEditor->PlayWorld
        && FAngelscriptManager::Get().FileChangesDetectedForReload.IsEmpty()
        && FAngelscriptManager::Get().FileDeletionsDetectedForReload.IsEmpty())) return false;
    const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / TEXT("SoloASDefaultsFixture.as"));
    if (!TestTrue(TEXT("Isolated fixture"), !FPaths::FileExists(Path) && !ScriptClass(TEXT("USoloASDefaultsLeaf")))) return false;
    FDelegateHandle Client = RegisterExplicitReloadClient(TEXT("SoloASDefaultsFixture"));
    if (!TestTrue(TEXT("Test reload client"), Client.IsValid())) return false;
    ON_SCOPE_EXIT { UnregisterExplicitReloadClient(Client); };
    if (!TestTrue(TEXT("Write isolated fixture"), FFileHelper::SaveStringToFile(Fixture(), *Path))) return false;
    ON_SCOPE_EXIT
    {
        TestTrue(TEXT("Delete fixture"), IFileManager::Get().Delete(*Path));
        Reload(*this, Client, Path, true);
    };
    TStrongObjectPtr<UBlueprint> LeafBP;
    TArray<TStrongObjectPtr<UBlueprint>> RetainedParents;
    TArray<TStrongObjectPtr<UBlueprint>> RetainedChildren;
    ON_SCOPE_EXIT
    {
        // 分层 GC：先在父/子蓝图类仍有效时回收瞬态实例与子蓝图，避免原生 UBlueprintGeneratedClass::DestroyPersistentUberGraphFrame 跳过失效父类。
        // Layered GC: collect transient instances and child Blueprints while parent classes remain valid so stock UBlueprintGeneratedClass::DestroyPersistentUberGraphFrame reaches UASClass.
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
        RetainedChildren.Reset();
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
        RetainedParents.Reset();
        LeafBP.Reset();
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
    };
    if (!Reload(*this, Client, Path, false)) return false;
    UClass* Leaf = ScriptClass(TEXT("USoloASDefaultsLeaf"));
    if (!TestNotNull(TEXT("Script inline class"), Leaf)) return false;
    LeafBP.Reset(Derive(Leaf));
    if (!TestNotNull(TEXT("Inline Blueprint"), LeafBP.Get())) return false;
    Leaf = LeafBP->GeneratedClass;
    *Field<int32>(Leaf->GetDefaultObject(), TEXT("Stamp")) = 99;
    Recompile(LeafBP.Get());
    Leaf = LeafBP->GeneratedClass;
    UWorld::InitializationValues Settings;
    Settings.InitializeScenes(false).AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false)
        .CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
    UClass* Component = ScriptClass(TEXT("USoloASDefaultsActorComponentChild"));
    bool bPassed = true;
    for (const bool bRegisteredCarrier : {false, true})
    {
        UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false,
            bRegisteredCarrier ? TEXT("DefaultsWorldScriptBP") : TEXT("DefaultsWorldStockBP"),
            nullptr, true, ERHIFeatureLevel::Num, &Settings);
        if (!TestNotNull(TEXT("Isolated world"), World)) return false;
        ON_SCOPE_EXIT
        {
            World->ClearFlags(RF_Standalone);
            World->GetOutermost()->SetDirtyFlag(false);
            World->DestroyWorld(false);
        };
        bPassed &= Exercise(*this, ScriptClass(TEXT("USoloASDefaultsObjectChild")), Leaf, World, nullptr, bRegisteredCarrier, RetainedParents, RetainedChildren);
        bPassed &= Exercise(*this, Component, Leaf, World, nullptr, bRegisteredCarrier, RetainedParents, RetainedChildren);
        bPassed &= Exercise(*this, ScriptClass(TEXT("USoloASDefaultsSceneComponentChild")), Leaf, World, nullptr, bRegisteredCarrier, RetainedParents, RetainedChildren);
        if (Component) bPassed &= Exercise(*this, ScriptClass(TEXT("ASoloASDefaultsActorChild")), Leaf, World, Component, bRegisteredCarrier, RetainedParents, RetainedChildren);
    }
    return bPassed;
}
#endif
