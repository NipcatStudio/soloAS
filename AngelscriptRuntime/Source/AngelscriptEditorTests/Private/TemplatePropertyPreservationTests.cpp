// SPDX-License-Identifier: MIT
// Copyright Cuviss Studio. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "AngelscriptManager.h"
#include "ClassGenerator/ASStruct.h"
#include "Components/ActorComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/TextProperty.h"
#include "UObject/UnrealType.h"

namespace
{
struct FTemplatePreservationScalarValues
{
	int32 StructInt = 0;
	FName StructName = NAME_None;
	FString StructStr;
	FSoftObjectPath SoftObjPath;
	FSoftObjectPath SoftClassPath;
	FName NameVal = NAME_None;
	FString StrVal;
	FText TextVal;
};

struct FTemplatePreservationReflectedFields
{
	FStructProperty* StructProp = nullptr;
	FIntProperty* StructIntProp = nullptr;
	FNameProperty* StructNameProp = nullptr;
	FStrProperty* StructStrProp = nullptr;
	FSoftObjectProperty* SoftObjProp = nullptr;
	FSoftClassProperty* SoftClassProp = nullptr;
	FNameProperty* NameProp = nullptr;
	FStrProperty* StrProp = nullptr;
	FTextProperty* TextProp = nullptr;

	FStructProperty* InstancedStructProp = nullptr;
	FObjectProperty* InstancedStructSubObjProp = nullptr;
	FIntProperty* InstancedStructTagProp = nullptr;
	FArrayProperty* InstancedArrayProp = nullptr;
	FObjectProperty* InstancedArrayInnerProp = nullptr;

	bool Resolve(FAutomationTestBase& Test, UClass* TargetClass, const TCHAR* ContextLabel, bool bResolveInstanced)
	{
		StructProp = FindFProperty<FStructProperty>(TargetClass, TEXT("StructVal"));
		if (!Test.TestTrue(*FString::Printf(TEXT("[%s] StructVal is a non-instanced FStructProperty"), ContextLabel),
			StructProp != nullptr && StructProp->Struct != nullptr && !StructProp->ContainsInstancedObjectProperty()))
		{
			return false;
		}
		StructIntProp = FindFProperty<FIntProperty>(StructProp->Struct, TEXT("IntField"));
		StructNameProp = FindFProperty<FNameProperty>(StructProp->Struct, TEXT("NameField"));
		StructStrProp = FindFProperty<FStrProperty>(StructProp->Struct, TEXT("StrField"));
		if (!Test.TestTrue(*FString::Printf(TEXT("[%s] FTemplatePreservationPayload inner fields exist"), ContextLabel),
			StructIntProp != nullptr && StructNameProp != nullptr && StructStrProp != nullptr))
		{
			return false;
		}

		SoftObjProp = FindFProperty<FSoftObjectProperty>(TargetClass, TEXT("SoftObjVal"));
		SoftClassProp = FindFProperty<FSoftClassProperty>(TargetClass, TEXT("SoftClassVal"));
		NameProp = FindFProperty<FNameProperty>(TargetClass, TEXT("NameVal"));
		StrProp = FindFProperty<FStrProperty>(TargetClass, TEXT("StrVal"));
		TextProp = FindFProperty<FTextProperty>(TargetClass, TEXT("TextVal"));
		if (!Test.TestTrue(*FString::Printf(TEXT("[%s] SoftObj/SoftClass/Name/Str/Text properties exist"), ContextLabel),
			SoftObjProp != nullptr && !SoftObjProp->IsA<FSoftClassProperty>()
			&& SoftClassProp != nullptr && SoftClassProp->IsA<FSoftObjectProperty>()
			&& NameProp != nullptr && StrProp != nullptr && TextProp != nullptr))
		{
			return false;
		}

		if (!bResolveInstanced)
		{
			return true;
		}

		InstancedStructProp = FindFProperty<FStructProperty>(TargetClass, TEXT("InstancedStructVal"));
		if (!Test.TestTrue(*FString::Printf(TEXT("[%s] InstancedStructVal has ContainsInstancedObjectProperty()"), ContextLabel),
			InstancedStructProp != nullptr && InstancedStructProp->Struct != nullptr
			&& InstancedStructProp->ContainsInstancedObjectProperty()))
		{
			return false;
		}
		InstancedStructSubObjProp = FindFProperty<FObjectProperty>(InstancedStructProp->Struct, TEXT("SubObj"));
		InstancedStructTagProp = FindFProperty<FIntProperty>(InstancedStructProp->Struct, TEXT("PayloadTag"));
		if (!Test.TestTrue(*FString::Printf(TEXT("[%s] FTemplateInstancedPayload inner fields exist"), ContextLabel),
			InstancedStructSubObjProp != nullptr && InstancedStructSubObjProp->ContainsInstancedObjectProperty()
			&& InstancedStructTagProp != nullptr))
		{
			return false;
		}

		InstancedArrayProp = FindFProperty<FArrayProperty>(TargetClass, TEXT("InstancedArrayVal"));
		InstancedArrayInnerProp = InstancedArrayProp ? CastField<FObjectProperty>(InstancedArrayProp->Inner) : nullptr;
		if (!Test.TestTrue(*FString::Printf(TEXT("[%s] InstancedArrayVal has ContainsInstancedObjectProperty()"), ContextLabel),
			InstancedArrayProp != nullptr && InstancedArrayProp->ContainsInstancedObjectProperty()
			&& InstancedArrayInnerProp != nullptr && InstancedArrayInnerProp->ContainsInstancedObjectProperty()))
		{
			return false;
		}

		return true;
	}

	void WriteScalars(UObject* Target, const FTemplatePreservationScalarValues& Values) const
	{
		void* StructMem = StructProp->ContainerPtrToValuePtr<void>(Target);
		StructIntProp->SetPropertyValue_InContainer(StructMem, Values.StructInt);
		StructNameProp->SetPropertyValue_InContainer(StructMem, Values.StructName);
		StructStrProp->SetPropertyValue_InContainer(StructMem, Values.StructStr);

		SoftObjProp->SetPropertyValue_InContainer(Target, FSoftObjectPtr(Values.SoftObjPath));
		SoftClassProp->SetPropertyValue_InContainer(Target, FSoftObjectPtr(Values.SoftClassPath));
		NameProp->SetPropertyValue_InContainer(Target, Values.NameVal);
		StrProp->SetPropertyValue_InContainer(Target, Values.StrVal);
		TextProp->SetPropertyValue_InContainer(Target, Values.TextVal);
	}

	void CopyScalarsFrom(UObject* Dest, const UObject* Source) const
	{
		StructProp->CopyCompleteValue_InContainer(Dest, Source);
		SoftObjProp->CopyCompleteValue_InContainer(Dest, Source);
		SoftClassProp->CopyCompleteValue_InContainer(Dest, Source);
		NameProp->CopyCompleteValue_InContainer(Dest, Source);
		StrProp->CopyCompleteValue_InContainer(Dest, Source);
		TextProp->CopyCompleteValue_InContainer(Dest, Source);
	}

	void VerifyScalars(FAutomationTestBase& Test, const UObject* Actual, const UObject* ExpectedTemplate,
		const FTemplatePreservationScalarValues& Expected, const TCHAR* CaseLabel) const
	{
		const void* StructMem = StructProp->ContainerPtrToValuePtr<const void>(Actual);
		Test.TestEqual(*FString::Printf(TEXT("%s: StructVal.IntField"), CaseLabel),
			StructIntProp->GetPropertyValue_InContainer(StructMem), Expected.StructInt);
		Test.TestEqual(*FString::Printf(TEXT("%s: StructVal.NameField"), CaseLabel),
			StructNameProp->GetPropertyValue_InContainer(StructMem), Expected.StructName);
		Test.TestEqual(*FString::Printf(TEXT("%s: StructVal.StrField"), CaseLabel),
			StructStrProp->GetPropertyValue_InContainer(StructMem), Expected.StructStr);
		Test.TestTrue(*FString::Printf(TEXT("%s: StructVal Identical_InContainer"), CaseLabel),
			StructProp->Identical_InContainer(Actual, ExpectedTemplate));

		Test.TestEqual(*FString::Printf(TEXT("%s: SoftObjVal"), CaseLabel),
			SoftObjProp->GetPropertyValue_InContainer(Actual).ToSoftObjectPath(), Expected.SoftObjPath);
		Test.TestTrue(*FString::Printf(TEXT("%s: SoftObjVal Identical_InContainer"), CaseLabel),
			SoftObjProp->Identical_InContainer(Actual, ExpectedTemplate));

		Test.TestEqual(*FString::Printf(TEXT("%s: SoftClassVal"), CaseLabel),
			SoftClassProp->GetPropertyValue_InContainer(Actual).ToSoftObjectPath(), Expected.SoftClassPath);
		Test.TestTrue(*FString::Printf(TEXT("%s: SoftClassVal Identical_InContainer"), CaseLabel),
			SoftClassProp->Identical_InContainer(Actual, ExpectedTemplate));

		Test.TestEqual(*FString::Printf(TEXT("%s: NameVal"), CaseLabel),
			NameProp->GetPropertyValue_InContainer(Actual), Expected.NameVal);
		Test.TestTrue(*FString::Printf(TEXT("%s: NameVal Identical_InContainer"), CaseLabel),
			NameProp->Identical_InContainer(Actual, ExpectedTemplate));

		Test.TestEqual(*FString::Printf(TEXT("%s: StrVal"), CaseLabel),
			StrProp->GetPropertyValue_InContainer(Actual), Expected.StrVal);
		Test.TestTrue(*FString::Printf(TEXT("%s: StrVal Identical_InContainer"), CaseLabel),
			StrProp->Identical_InContainer(Actual, ExpectedTemplate));

		Test.TestEqual(*FString::Printf(TEXT("%s: TextVal string"), CaseLabel),
			TextProp->GetPropertyValue_InContainer(Actual).ToString(), Expected.TextVal.ToString());
		Test.TestTrue(*FString::Printf(TEXT("%s: TextVal Identical_InContainer"), CaseLabel),
			TextProp->Identical_InContainer(Actual, ExpectedTemplate));
	}

	void ClearInstancedFields(UObject* Target) const
	{
		if (Target == nullptr)
		{
			return;
		}
		if (InstancedStructProp != nullptr)
		{
			InstancedStructProp->ClearValue_InContainer(Target);
		}
		if (InstancedArrayProp != nullptr)
		{
			InstancedArrayProp->ClearValue_InContainer(Target);
		}
	}
};

int32 NextTemplatePreservationGeneration()
{
	static int32 Counter = 0;
	return ++Counter;
}

FString BuildTemplatePreservationScriptSource(const FString& Suffix, bool bIncludeInstancedFields)
{
	FString Source = TEXT("#if EDITOR\n");
	if (bIncludeInstancedFields)
	{
		Source += FString::Printf(TEXT(
			"UCLASS(EditInlineNew, DefaultToInstanced)\n"
			"class UTemplatePreservationSubObj_%s : UObject\n"
			"{\n"
			"    UPROPERTY(EditAnywhere, BlueprintReadWrite)\n"
			"    int TagValue = 10;\n"
			"\n"
			"    UPROPERTY(EditAnywhere, BlueprintReadWrite)\n"
			"    FName SubName = n\"ScriptSubDefault\";\n"
			"}\n"
			"\n"
			"struct FTemplateInstancedPayload_%s\n"
			"{\n"
			"    UPROPERTY(EditAnywhere, BlueprintReadWrite, Instanced)\n"
			"    UTemplatePreservationSubObj_%s SubObj;\n"
			"\n"
			"    UPROPERTY(EditAnywhere, BlueprintReadWrite)\n"
			"    int PayloadTag = 22;\n"
			"}\n\n"), *Suffix, *Suffix, *Suffix);
	}

	Source += FString::Printf(TEXT(
		"struct FTemplatePreservationPayload_%s\n"
		"{\n"
		"    UPROPERTY(EditAnywhere, BlueprintReadWrite)\n"
		"    int IntField = 11;\n"
		"\n"
		"    UPROPERTY(EditAnywhere, BlueprintReadWrite)\n"
		"    FName NameField = n\"ScriptStructName\";\n"
		"\n"
		"    UPROPERTY(EditAnywhere, BlueprintReadWrite)\n"
		"    FString StrField = \"ScriptStructStr\";\n"
		"}\n\n"), *Suffix);

	const FString InstancedMembers = bIncludeInstancedFields
		? FString::Printf(TEXT(
			"\n"
			"    UPROPERTY(EditAnywhere, BlueprintReadWrite, Instanced)\n"
			"    FTemplateInstancedPayload_%s InstancedStructVal;\n"
			"\n"
			"    UPROPERTY(EditAnywhere, BlueprintReadWrite, Instanced)\n"
			"    TArray<UTemplatePreservationSubObj_%s> InstancedArrayVal;\n"), *Suffix, *Suffix)
		: FString();

	for (const TPair<FString, FString>& BasePair : TArray<TPair<FString, FString>>{
		{FString::Printf(TEXT("UTemplatePreservationObjBase_%s"), *Suffix), TEXT("UObject")},
		{FString::Printf(TEXT("UTemplatePreservationCompBase_%s"), *Suffix), TEXT("UActorComponent")}})
	{
		Source += FString::Printf(TEXT(
			"class %s : %s\n"
			"{\n"
			"    UPROPERTY(EditAnywhere, BlueprintReadWrite)\n"
			"    FTemplatePreservationPayload_%s StructVal;\n"
			"\n"
			"    UPROPERTY(EditAnywhere, BlueprintReadWrite)\n"
			"    TSoftObjectPtr<UObject> SoftObjVal = TSoftObjectPtr<UObject>(FSoftObjectPath(\"/Script/CoreUObject.Object\"));\n"
			"\n"
			"    UPROPERTY(EditAnywhere, BlueprintReadWrite)\n"
			"    TSoftClassPtr<UObject> SoftClassVal = TSoftClassPtr<UObject>(FSoftObjectPath(\"/Script/CoreUObject.Object\"));\n"
			"\n"
			"    UPROPERTY(EditAnywhere, BlueprintReadWrite)\n"
			"    FName NameVal = n\"ScriptDefaultName\";\n"
			"\n"
			"    UPROPERTY(EditAnywhere, BlueprintReadWrite)\n"
			"    FString StrVal = \"ScriptDefaultStr\";\n"
			"\n"
			"    UPROPERTY(EditAnywhere, BlueprintReadWrite)\n"
			"    FText TextVal = FText::FromString(\"ScriptDefaultText\");\n"
			"%s"
			"}\n\n"), *BasePair.Key, *BasePair.Value, *Suffix, *InstancedMembers);
	}

	Source += TEXT("#endif\n");
	return Source;
}

bool CompileTemporaryScriptFile(FAngelscriptManager& Manager, const FAngelscriptManager::FFilenamePair& File)
{
	Manager.FileChangesDetectedForReload.AddUnique(File);
	for (int32 Attempt = 0; Attempt < 40 && Manager.FileChangesDetectedForReload.Contains(File); ++Attempt)
	{
		Manager.CheckForHotReload(ECompileType::FullReload);
		if (Manager.FileChangesDetectedForReload.Contains(File))
		{
			FPlatformProcess::Sleep(0.025f);
		}
	}
	return !Manager.FileChangesDetectedForReload.Contains(File);
}

void RemoveTemporaryScriptFile(FAutomationTestBase& Test, FAngelscriptManager& Manager, const FAngelscriptManager::FFilenamePair& File)
{
	IFileManager::Get().Delete(*File.AbsolutePath);
	Manager.FileChangesDetectedForReload.Remove(File);
	Manager.FileDeletionsDetectedForReload.AddUnique(File);
	for (int32 Attempt = 0; Attempt < 40 && Manager.FileDeletionsDetectedForReload.Contains(File); ++Attempt)
	{
		Manager.CheckForHotReload(ECompileType::FullReload);
		if (Manager.FileDeletionsDetectedForReload.Contains(File))
		{
			FPlatformProcess::Sleep(0.025f);
		}
	}
	Test.TestFalse(TEXT("Temporary AS file removed after FullReload"), FPaths::FileExists(File.AbsolutePath));
}

void ReparentAndRetireTemporaryBlueprint(UBlueprint* Blueprint, UClass* NativeParent, const FTemplatePreservationReflectedFields* Fields)
{
	if (!IsValid(Blueprint))
	{
		return;
	}
	if (Blueprint->GeneratedClass && Fields)
	{
		Fields->ClearInstancedFields(Blueprint->GeneratedClass->GetDefaultObject(false));
	}
	Blueprint->ParentClass = NativeParent;
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
	FKismetEditorUtilities::CompileBlueprint(Blueprint);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTemplatePropertyPreservationNewAndDuplicateTest,
	"SoloAS.TemplatePropertyPreservation.NewObjectAndDuplicateObject",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTemplatePropertyPreservationNewAndDuplicateTest::RunTest(const FString&)
{
	FAngelscriptManager& Manager = FAngelscriptManager::Get();
	const FString Suffix = FString::Printf(TEXT("Scalar_%d"), NextTemplatePreservationGeneration());
	const FString Relative = FString::Printf(TEXT("TemplatePropertyPreservation_%s_Test.as"), *Suffix);
	const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FAngelscriptManager::GetScriptRootDirectory(), Relative));
	const FAngelscriptManager::FFilenamePair File{Path, Relative};
	if (!TestFalse(TEXT("Temporary AS file is initially absent"), FPaths::FileExists(Path)))
	{
		return false;
	}

	TStrongObjectPtr<UPackage> TempPackage;
	TStrongObjectPtr<UBlueprint> ObjBlueprint;
	TStrongObjectPtr<UBlueprint> CompBlueprint;
	TStrongObjectPtr<UBlueprint> CarrierBlueprint;
	TArray<TStrongObjectPtr<UObject>> CreatedObjects;
	FTemplatePreservationReflectedFields ObjFields;
	FTemplatePreservationReflectedFields CompFields;
	bool bScriptWritten = false;

	ON_SCOPE_EXIT
	{
		for (TStrongObjectPtr<UObject>& Entry : CreatedObjects)
		{
			UObject* Obj = Entry.Get();
			Entry.Reset();
			if (IsValid(Obj) && !Obj->HasAnyFlags(RF_ClassDefaultObject))
			{
				Obj->ClearFlags(RF_Public | RF_ArchetypeObject);
				Obj->MarkAsGarbage();
			}
		}
		CreatedObjects.Empty();

		ReparentAndRetireTemporaryBlueprint(ObjBlueprint.Get(), UObject::StaticClass(), &ObjFields);
		ReparentAndRetireTemporaryBlueprint(CompBlueprint.Get(), UActorComponent::StaticClass(), &CompFields);
		ObjBlueprint.Reset();
		CompBlueprint.Reset();
		CarrierBlueprint.Reset();
		TempPackage.Reset();
		CollectGarbage(RF_NoFlags, true);

		if (bScriptWritten)
		{
			RemoveTemporaryScriptFile(*this, Manager, File);
		}
	};

	bScriptWritten = FFileHelper::SaveStringToFile(BuildTemplatePreservationScriptSource(Suffix, false), *Path);
	if (!TestTrue(TEXT("Temporary AS module compiles"), bScriptWritten && CompileTemporaryScriptFile(Manager, File)))
	{
		return false;
	}

	const auto ObjClassDesc = Manager.GetClass(*FString::Printf(TEXT("UTemplatePreservationObjBase_%s"), *Suffix));
	const auto CompClassDesc = Manager.GetClass(*FString::Printf(TEXT("UTemplatePreservationCompBase_%s"), *Suffix));
	UClass* ScriptObjClass = ObjClassDesc.IsValid() ? ObjClassDesc->Class : nullptr;
	UClass* ScriptCompClass = CompClassDesc.IsValid() ? CompClassDesc->Class : nullptr;
	if (!TestTrue(TEXT("Generated AS UObject and UActorComponent base classes exist"),
		ScriptObjClass != nullptr && ScriptCompClass != nullptr))
	{
		return false;
	}

	TempPackage.Reset(CreatePackage(*FString::Printf(TEXT("/Temp/SoloASTemplatePreservation_%s"), *FGuid::NewGuid().ToString())));
	ObjBlueprint.Reset(FKismetEditorUtilities::CreateBlueprint(ScriptObjClass, TempPackage.Get(), TEXT("BP_TemplateObj"),
		BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass()));
	CompBlueprint.Reset(FKismetEditorUtilities::CreateBlueprint(ScriptCompClass, TempPackage.Get(), TEXT("BP_TemplateComp"),
		BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass()));
	CarrierBlueprint.Reset(FKismetEditorUtilities::CreateBlueprint(UObject::StaticClass(), TempPackage.Get(), TEXT("BP_ArchetypeCarrier"),
		BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass()));

	if (!TestTrue(TEXT("Blueprint subclasses and carrier Blueprint compiled"),
		ObjBlueprint.IsValid() && ObjBlueprint->GeneratedClass != nullptr
		&& CompBlueprint.IsValid() && CompBlueprint->GeneratedClass != nullptr
		&& CarrierBlueprint.IsValid() && CarrierBlueprint->GeneratedClass != nullptr))
	{
		return false;
	}

	FKismetEditorUtilities::CompileBlueprint(ObjBlueprint.Get());
	FKismetEditorUtilities::CompileBlueprint(CompBlueprint.Get());
	FKismetEditorUtilities::CompileBlueprint(CarrierBlueprint.Get());
	TempPackage->SetDirtyFlag(false);

	UClass* ObjBPClass = ObjBlueprint->GeneratedClass;
	UClass* CompBPClass = CompBlueprint->GeneratedClass;
	if (!ObjFields.Resolve(*this, ObjBPClass, TEXT("BP_TemplateObj"), false)
		|| !CompFields.Resolve(*this, CompBPClass, TEXT("BP_TemplateComp"), false))
	{
		return false;
	}

	const FTemplatePreservationScalarValues ScriptDefaults{
		11,
		FName(TEXT("ScriptStructName")),
		TEXT("ScriptStructStr"),
		FSoftObjectPath(TEXT("/Script/CoreUObject.Object")),
		FSoftObjectPath(TEXT("/Script/CoreUObject.Object")),
		FName(TEXT("ScriptDefaultName")),
		TEXT("ScriptDefaultStr"),
		FText::FromString(TEXT("ScriptDefaultText"))
	};

	const FTemplatePreservationScalarValues BpCdoOverrides{
		22,
		FName(TEXT("BpStructName")),
		TEXT("BpStructStr"),
		FSoftObjectPath(TEXT("/Script/Engine.Actor")),
		FSoftObjectPath(TEXT("/Script/Engine.Actor")),
		FName(TEXT("BpOverrideName")),
		TEXT("BpOverrideStr"),
		FText::FromString(TEXT("BpOverrideText"))
	};

	const FTemplatePreservationScalarValues ForwardTemplateValues{
		333,
		FName(TEXT("TemplateStructName")),
		TEXT("TemplateStructStr"),
		FSoftObjectPath(TEXT("/Script/Engine.Pawn")),
		FSoftObjectPath(TEXT("/Script/Engine.Pawn")),
		FName(TEXT("TemplateOverrideName")),
		TEXT("TemplateOverrideStr"),
		FText::FromString(TEXT("TemplateOverrideText"))
	};

	const FTemplatePreservationScalarValues ClearedEmptyValues{
		0,
		NAME_None,
		FString(),
		FSoftObjectPath(),
		FSoftObjectPath(),
		NAME_None,
		FString(),
		FText::GetEmpty()
	};

	UObject* CarrierCDO = CarrierBlueprint->GeneratedClass->GetDefaultObject();
	UObject* CarrierInstance = NewObject<UObject>(TempPackage.Get(), CarrierBlueprint->GeneratedClass, NAME_None, RF_Transient);
	CreatedObjects.Emplace(CarrierInstance);

	struct FTargetCase
	{
		const TCHAR* Label;
		UClass* ScriptClass;
		UClass* BPClass;
		const FTemplatePreservationReflectedFields* Fields;
	};

	const FTargetCase Cases[] = {
		{TEXT("UObjectBase(StaticObjectConstructor)"), ScriptObjClass, ObjBPClass, &ObjFields},
		{TEXT("UActorComponentBase(StaticComponentConstructor)"), ScriptCompClass, CompBPClass, &CompFields},
	};

	for (const FTargetCase& Case : Cases)
	{
		const UObject* ScriptCDO = Case.ScriptClass->GetDefaultObject();
		Case.Fields->VerifyScalars(*this, ScriptCDO, ScriptCDO, ScriptDefaults,
			*FString::Printf(TEXT("[%s] ScriptCDO baseline"), Case.Label));

		UObject* BpCDO = Case.BPClass->GetDefaultObject();
		Case.Fields->WriteScalars(BpCDO, BpCdoOverrides);

		// Ordinary NewObject without ExplicitTemplate must still receive Blueprint CDO overrides.
		UObject* DefaultInst = NewObject<UObject>(TempPackage.Get(), Case.BPClass, NAME_None, RF_Transient);
		CreatedObjects.Emplace(DefaultInst);
		Case.Fields->VerifyScalars(*this, DefaultInst, BpCDO, BpCdoOverrides,
			*FString::Printf(TEXT("[%s] Default NewObject (no ExplicitTemplate)"), Case.Label));

		auto VerifyExplicitTemplateScenario = [&](const TCHAR* SubCaseName, const FName ArchetypeSubName,
			const FTemplatePreservationScalarValues& ExpectedValues)
		{
			UObject* ArchetypeTemplate = NewObject<UObject>(CarrierCDO, Case.BPClass, ArchetypeSubName,
				RF_Public | RF_ArchetypeObject | RF_Transient);
			CreatedObjects.Emplace(ArchetypeTemplate);
			Case.Fields->WriteScalars(ArchetypeTemplate, ExpectedValues);

			// 1) NewObject(..., ExplicitTemplate, true) -> bGraphEnabled == true
			UObject* NewInst = NewObject<UObject>(TempPackage.Get(), Case.BPClass, NAME_None,
				RF_Transient, ArchetypeTemplate, /*bCopyTransientsFromClassDefaults=*/ true);
			CreatedObjects.Emplace(NewInst);
			Case.Fields->VerifyScalars(*this, NewInst, ArchetypeTemplate, ExpectedValues,
				*FString::Printf(TEXT("[%s | %s] NewObject(bGraphEnabled=true)"), Case.Label, SubCaseName));

			// 2) DuplicateObject(LiveSub, Outer) -> bGraphEnabled == false, LiveSub->GetArchetype() == ArchetypeTemplate != BpCDO
			UObject* LiveSub = NewObject<UObject>(CarrierInstance, Case.BPClass, ArchetypeSubName,
				RF_Transient, ArchetypeTemplate, /*bCopyTransientsFromClassDefaults=*/ true);
			CreatedObjects.Emplace(LiveSub);
			TestTrue(*FString::Printf(TEXT("[%s | %s] LiveSub resolves ExplicitTemplate as GetArchetype()"), Case.Label, SubCaseName),
				LiveSub->GetArchetype() == ArchetypeTemplate && ArchetypeTemplate != BpCDO);
			// Ensure LiveSub has 0 delta relative to its archetype so FDuplicateDataWriter writes 0 delta properties,
			// isolating construction-time template preservation under bGraphEnabled == false.
			Case.Fields->CopyScalarsFrom(LiveSub, ArchetypeTemplate);

			UObject* DupInst = DuplicateObject<UObject>(LiveSub, TempPackage.Get());
			CreatedObjects.Emplace(DupInst);
			if (TestNotNull(*FString::Printf(TEXT("[%s | %s] DuplicateObject succeeded"), Case.Label, SubCaseName), DupInst))
			{
				Case.Fields->VerifyScalars(*this, DupInst, ArchetypeTemplate, ExpectedValues,
					*FString::Printf(TEXT("[%s | %s] DuplicateObject(bGraphEnabled=false)"), Case.Label, SubCaseName));
			}
		};

		VerifyExplicitTemplateScenario(
			TEXT("ForwardNonEmptyOverride"),
			*FString::Printf(TEXT("ForwardTpl_%s"), *Case.BPClass->GetName()),
			ForwardTemplateValues);

		VerifyExplicitTemplateScenario(
			TEXT("ReverseClearToEmpty"),
			*FString::Printf(TEXT("ClearedEmptyTpl_%s"), *Case.BPClass->GetName()),
			ClearedEmptyValues);

		VerifyExplicitTemplateScenario(
			TEXT("ReverseResetToScriptDefault"),
			*FString::Printf(TEXT("ResetScriptTpl_%s"), *Case.BPClass->GetName()),
			ScriptDefaults);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTemplatePropertyPreservationInstancedSafetyTest,
	"SoloAS.TemplatePropertyPreservation.InstancedPropertySafety",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTemplatePropertyPreservationInstancedSafetyTest::RunTest(const FString&)
{
	FAngelscriptManager& Manager = FAngelscriptManager::Get();
	const FString Suffix = FString::Printf(TEXT("Instanced_%d"), NextTemplatePreservationGeneration());
	const FString Relative = FString::Printf(TEXT("TemplatePropertyPreservation_%s_Test.as"), *Suffix);
	const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FAngelscriptManager::GetScriptRootDirectory(), Relative));
	const FAngelscriptManager::FFilenamePair File{Path, Relative};
	if (!TestFalse(TEXT("Temporary AS file is initially absent"), FPaths::FileExists(Path)))
	{
		return false;
	}

	TStrongObjectPtr<UPackage> TempPackage;
	TStrongObjectPtr<UBlueprint> ObjBlueprint;
	TStrongObjectPtr<UBlueprint> CompBlueprint;
	TStrongObjectPtr<UBlueprint> CarrierBlueprint;
	TArray<TStrongObjectPtr<UObject>> PinnedTemplates;
	FTemplatePreservationReflectedFields ObjFields;
	FTemplatePreservationReflectedFields CompFields;
	bool bScriptWritten = false;

	ON_SCOPE_EXIT
	{
		for (TStrongObjectPtr<UObject>& Entry : PinnedTemplates)
		{
			UObject* Obj = Entry.Get();
			Entry.Reset();
			if (IsValid(Obj) && !Obj->HasAnyFlags(RF_ClassDefaultObject))
			{
				if (ObjBlueprint.IsValid() && Obj->IsA(ObjBlueprint->GeneratedClass))
				{
					ObjFields.ClearInstancedFields(Obj);
				}
				if (CompBlueprint.IsValid() && Obj->IsA(CompBlueprint->GeneratedClass))
				{
					CompFields.ClearInstancedFields(Obj);
				}
				Obj->ClearFlags(RF_Public | RF_ArchetypeObject);
				Obj->MarkAsGarbage();
			}
		}
		PinnedTemplates.Empty();

		ReparentAndRetireTemporaryBlueprint(ObjBlueprint.Get(), UObject::StaticClass(), &ObjFields);
		ReparentAndRetireTemporaryBlueprint(CompBlueprint.Get(), UActorComponent::StaticClass(), &CompFields);
		ObjBlueprint.Reset();
		CompBlueprint.Reset();
		CarrierBlueprint.Reset();
		TempPackage.Reset();
		CollectGarbage(RF_NoFlags, true);

		if (bScriptWritten)
		{
			RemoveTemporaryScriptFile(*this, Manager, File);
		}
	};

	bScriptWritten = FFileHelper::SaveStringToFile(BuildTemplatePreservationScriptSource(Suffix, true), *Path);
	if (!TestTrue(TEXT("Temporary AS module compiles"), bScriptWritten && CompileTemporaryScriptFile(Manager, File)))
	{
		return false;
	}

	const auto SubObjDesc = Manager.GetClass(*FString::Printf(TEXT("UTemplatePreservationSubObj_%s"), *Suffix));
	const auto ObjClassDesc = Manager.GetClass(*FString::Printf(TEXT("UTemplatePreservationObjBase_%s"), *Suffix));
	const auto CompClassDesc = Manager.GetClass(*FString::Printf(TEXT("UTemplatePreservationCompBase_%s"), *Suffix));
	UClass* SubObjClass = SubObjDesc.IsValid() ? SubObjDesc->Class : nullptr;
	UClass* ScriptObjClass = ObjClassDesc.IsValid() ? ObjClassDesc->Class : nullptr;
	UClass* ScriptCompClass = CompClassDesc.IsValid() ? CompClassDesc->Class : nullptr;
	if (!TestTrue(TEXT("Generated AS SubObj, UObject, and UActorComponent classes exist"),
		SubObjClass != nullptr && ScriptObjClass != nullptr && ScriptCompClass != nullptr))
	{
		return false;
	}

	FIntProperty* SubTagProp = FindFProperty<FIntProperty>(SubObjClass, TEXT("TagValue"));
	FNameProperty* SubNameProp = FindFProperty<FNameProperty>(SubObjClass, TEXT("SubName"));
	if (!TestTrue(TEXT("UTemplatePreservationSubObj properties exist"), SubTagProp != nullptr && SubNameProp != nullptr))
	{
		return false;
	}

	TempPackage.Reset(CreatePackage(*FString::Printf(TEXT("/Temp/SoloASTemplateInstancedSafety_%s"), *FGuid::NewGuid().ToString())));
	ObjBlueprint.Reset(FKismetEditorUtilities::CreateBlueprint(ScriptObjClass, TempPackage.Get(), TEXT("BP_InstancedSafetyObj"),
		BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass()));
	CompBlueprint.Reset(FKismetEditorUtilities::CreateBlueprint(ScriptCompClass, TempPackage.Get(), TEXT("BP_InstancedSafetyComp"),
		BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass()));
	CarrierBlueprint.Reset(FKismetEditorUtilities::CreateBlueprint(UObject::StaticClass(), TempPackage.Get(), TEXT("BP_InstancedCarrier"),
		BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass()));

	if (!TestTrue(TEXT("Blueprint subclasses and carrier Blueprint compiled"),
		ObjBlueprint.IsValid() && ObjBlueprint->GeneratedClass != nullptr
		&& CompBlueprint.IsValid() && CompBlueprint->GeneratedClass != nullptr
		&& CarrierBlueprint.IsValid() && CarrierBlueprint->GeneratedClass != nullptr))
	{
		return false;
	}

	FKismetEditorUtilities::CompileBlueprint(ObjBlueprint.Get());
	FKismetEditorUtilities::CompileBlueprint(CompBlueprint.Get());
	FKismetEditorUtilities::CompileBlueprint(CarrierBlueprint.Get());
	TempPackage->SetDirtyFlag(false);

	UClass* ObjBPClass = ObjBlueprint->GeneratedClass;
	UClass* CompBPClass = CompBlueprint->GeneratedClass;
	if (!ObjFields.Resolve(*this, ObjBPClass, TEXT("BP_InstancedSafetyObj"), true)
		|| !CompFields.Resolve(*this, CompBPClass, TEXT("BP_InstancedSafetyComp"), true))
	{
		return false;
	}

	auto MakeSubObj = [&](UObject* Outer, const TCHAR* Name, int32 TagVal, const FName& LabelName) -> UObject*
	{
		UObject* Child = NewObject<UObject>(Outer, SubObjClass, Name ? FName(Name) : NAME_None, RF_Transient);
		SubTagProp->SetPropertyValue_InContainer(Child, TagVal);
		SubNameProp->SetPropertyValue_InContainer(Child, LabelName);
		return Child;
	};

	auto PopulateInstancedContainer = [&](UObject* Owner, const FTemplatePreservationReflectedFields& Fields,
		int32 StructSubTag, const FName& StructSubName, int32 PayloadTag, const TArray<int32>& ArrayTags, const TCHAR* Prefix)
	{
		void* StructMem = Fields.InstancedStructProp->ContainerPtrToValuePtr<void>(Owner);
		UObject* StructSub = MakeSubObj(Owner, *FString::Printf(TEXT("%s_StructSub"), Prefix), StructSubTag, StructSubName);
		Fields.InstancedStructSubObjProp->SetObjectPropertyValue_InContainer(StructMem, StructSub);
		Fields.InstancedStructTagProp->SetPropertyValue_InContainer(StructMem, PayloadTag);

		FScriptArrayHelper ArrayHelper(Fields.InstancedArrayProp, Fields.InstancedArrayProp->ContainerPtrToValuePtr<void>(Owner));
		ArrayHelper.EmptyAndAddValues(ArrayTags.Num());
		for (int32 Idx = 0; Idx < ArrayTags.Num(); ++Idx)
		{
			UObject* Elem = MakeSubObj(Owner, *FString::Printf(TEXT("%s_ArrSub_%d"), Prefix, Idx),
				ArrayTags[Idx], *FString::Printf(TEXT("%s_ArrName_%d"), Prefix, Idx));
			Fields.InstancedArrayInnerProp->SetObjectPropertyValue(ArrayHelper.GetRawPtr(Idx), Elem);
		}
	};

	auto ReadStructChild = [&](UObject* Owner, const FTemplatePreservationReflectedFields& Fields, int32& OutPayloadTag) -> UObject*
	{
		const void* StructMem = Fields.InstancedStructProp->ContainerPtrToValuePtr<const void>(Owner);
		OutPayloadTag = Fields.InstancedStructTagProp->GetPropertyValue_InContainer(StructMem);
		return Fields.InstancedStructSubObjProp->GetObjectPropertyValue_InContainer(StructMem);
	};

	auto ReadArrayChildren = [&](UObject* Owner, const FTemplatePreservationReflectedFields& Fields) -> TArray<UObject*>
	{
		TArray<UObject*> Result;
		FScriptArrayHelper ArrayHelper(Fields.InstancedArrayProp, Fields.InstancedArrayProp->ContainerPtrToValuePtr<void>(Owner));
		for (int32 Idx = 0; Idx < ArrayHelper.Num(); ++Idx)
		{
			Result.Add(Fields.InstancedArrayInnerProp->GetObjectPropertyValue(ArrayHelper.GetRawPtr(Idx)));
		}
		return Result;
	};

	UObject* CarrierCDO = CarrierBlueprint->GeneratedClass->GetDefaultObject();

	struct FInstancedCase
	{
		const TCHAR* Label;
		UClass* BPClass;
		const FTemplatePreservationReflectedFields* Fields;
	};

	const FInstancedCase Cases[] = {
		{TEXT("UObjectBase(StaticObjectConstructor)"), ObjBPClass, &ObjFields},
		{TEXT("UActorComponentBase(StaticComponentConstructor)"), CompBPClass, &CompFields},
	};

	for (const FInstancedCase& Case : Cases)
	{
		UObject* BpCDO = Case.BPClass->GetDefaultObject();
		PopulateInstancedContainer(BpCDO, *Case.Fields, 100, FName(TEXT("CdoStructSub")), 110, {101, 102}, TEXT("CDO"));

		int32 CdoPayloadTag = 0;
		UObject* CdoStructChild = ReadStructChild(BpCDO, *Case.Fields, CdoPayloadTag);
		TArray<UObject*> CdoArrayChildren = ReadArrayChildren(BpCDO, *Case.Fields);

		const FName ArchetypeSubName(*FString::Printf(TEXT("InstTpl_%s"), *Case.BPClass->GetName()));
		UObject* ArchetypeTemplate = NewObject<UObject>(CarrierCDO, Case.BPClass, ArchetypeSubName,
			RF_Public | RF_ArchetypeObject | RF_Transient);
		PinnedTemplates.Emplace(ArchetypeTemplate);
		PopulateInstancedContainer(ArchetypeTemplate, *Case.Fields, 200, FName(TEXT("TplStructSub")), 220, {201, 202, 203}, TEXT("TPL"));

		int32 TplPayloadTag = 0;
		UObject* TplStructChild = ReadStructChild(ArchetypeTemplate, *Case.Fields, TplPayloadTag);
		TArray<UObject*> TplArrayChildren = ReadArrayChildren(ArchetypeTemplate, *Case.Fields);

		TSet<UObject*> ForbiddenAliases;
		ForbiddenAliases.Add(CdoStructChild);
		for (UObject* C : CdoArrayChildren) ForbiddenAliases.Add(C);
		ForbiddenAliases.Add(TplStructChild);
		for (UObject* C : TplArrayChildren) ForbiddenAliases.Add(C);

		// 1) NewObject(..., ExplicitTemplate, true) -> bGraphEnabled == true
		TStrongObjectPtr<UObject> NewInst(NewObject<UObject>(GetTransientPackage(), Case.BPClass, NAME_None,
			RF_Transient, ArchetypeTemplate, /*bCopyTransientsFromClassDefaults=*/ true));

		int32 NewPayloadTag = 0;
		UObject* NewStructChild = ReadStructChild(NewInst.Get(), *Case.Fields, NewPayloadTag);
		TArray<UObject*> NewArrayChildren = ReadArrayChildren(NewInst.Get(), *Case.Fields);

		TestEqual(*FString::Printf(TEXT("[%s] NewObject InstancedStructVal.PayloadTag"), Case.Label), NewPayloadTag, 220);
		if (TestNotNull(*FString::Printf(TEXT("[%s] NewObject InstancedStructVal.SubObj is non-null"), Case.Label), NewStructChild))
		{
			TestTrue(*FString::Printf(TEXT("[%s] NewObject InstancedStructVal.SubObj has no aliasing and Outer == NewObj"), Case.Label),
				!ForbiddenAliases.Contains(NewStructChild) && NewStructChild->GetOuter() == NewInst.Get());
			TestEqual(*FString::Printf(TEXT("[%s] NewObject InstancedStructVal.SubObj TagValue"), Case.Label),
				SubTagProp->GetPropertyValue_InContainer(NewStructChild), 200);
			TestEqual(*FString::Printf(TEXT("[%s] NewObject InstancedStructVal.SubObj SubName"), Case.Label),
				SubNameProp->GetPropertyValue_InContainer(NewStructChild), FName(TEXT("TplStructSub")));
		}

		if (TestEqual(*FString::Printf(TEXT("[%s] NewObject InstancedArrayVal count"), Case.Label), NewArrayChildren.Num(), 3))
		{
			for (int32 Idx = 0; Idx < 3; ++Idx)
			{
				UObject* Elem = NewArrayChildren[Idx];
				if (TestNotNull(*FString::Printf(TEXT("[%s] NewObject InstancedArrayVal[%d] non-null"), Case.Label, Idx), Elem))
				{
					TestTrue(*FString::Printf(TEXT("[%s] NewObject InstancedArrayVal[%d] unaliased and Outer == NewObj"), Case.Label, Idx),
						!ForbiddenAliases.Contains(Elem) && Elem->GetOuter() == NewInst.Get());
					TestEqual(*FString::Printf(TEXT("[%s] NewObject InstancedArrayVal[%d] TagValue"), Case.Label, Idx),
						SubTagProp->GetPropertyValue_InContainer(Elem), 201 + Idx);
				}
			}
		}

		// 2a) DuplicateObject(NewInst, Outer) -> bGraphEnabled == false (archetype == BpCDO, full runtime state duplicated)
		TStrongObjectPtr<UObject> DupInst(DuplicateObject<UObject>(NewInst.Get(), GetTransientPackage()));
		int32 DupPayloadTag = 0;
		UObject* DupStructChild = DupInst.IsValid() ? ReadStructChild(DupInst.Get(), *Case.Fields, DupPayloadTag) : nullptr;
		TArray<UObject*> DupArrayChildren = DupInst.IsValid() ? ReadArrayChildren(DupInst.Get(), *Case.Fields) : TArray<UObject*>();

		TSet<UObject*> DupForbiddenAliases = ForbiddenAliases;
		if (NewStructChild) DupForbiddenAliases.Add(NewStructChild);
		for (UObject* C : NewArrayChildren) if (C) DupForbiddenAliases.Add(C);

		if (TestNotNull(*FString::Printf(TEXT("[%s] DuplicateObject(NewInst) instance created"), Case.Label), DupInst.Get()))
		{
			TestEqual(*FString::Printf(TEXT("[%s] DuplicateObject(NewInst) InstancedStructVal.PayloadTag"), Case.Label), DupPayloadTag, 220);
			if (TestNotNull(*FString::Printf(TEXT("[%s] DuplicateObject(NewInst) InstancedStructVal.SubObj non-null"), Case.Label), DupStructChild))
			{
				TestTrue(*FString::Printf(TEXT("[%s] DuplicateObject(NewInst) InstancedStructVal.SubObj unaliased and Outer == DupInst"), Case.Label),
					!DupForbiddenAliases.Contains(DupStructChild) && DupStructChild->GetOuter() == DupInst.Get());
				TestEqual(*FString::Printf(TEXT("[%s] DuplicateObject(NewInst) InstancedStructVal.SubObj TagValue"), Case.Label),
					SubTagProp->GetPropertyValue_InContainer(DupStructChild), 200);
			}

			if (TestEqual(*FString::Printf(TEXT("[%s] DuplicateObject(NewInst) InstancedArrayVal count"), Case.Label), DupArrayChildren.Num(), 3))
			{
				for (int32 Idx = 0; Idx < 3; ++Idx)
				{
					UObject* Elem = DupArrayChildren[Idx];
					if (TestNotNull(*FString::Printf(TEXT("[%s] DuplicateObject(NewInst) InstancedArrayVal[%d] non-null"), Case.Label, Idx), Elem))
					{
						TestTrue(*FString::Printf(TEXT("[%s] DuplicateObject(NewInst) InstancedArrayVal[%d] unaliased and Outer == DupInst"), Case.Label, Idx),
							!DupForbiddenAliases.Contains(Elem) && Elem->GetOuter() == DupInst.Get());
						TestEqual(*FString::Printf(TEXT("[%s] DuplicateObject(NewInst) InstancedArrayVal[%d] TagValue"), Case.Label, Idx),
							SubTagProp->GetPropertyValue_InContainer(Elem), 201 + Idx);
					}
				}
			}
		}

		// 2b) DuplicateObject(LiveSource, Outer) -> bGraphEnabled == false AND bHasExplicitTemplate == true
		// Verifies the (!bGraphEnabled && bContainsInstanced) guard never writes un-instanced ArchetypeTemplate subobject pointers back.
		TStrongObjectPtr<UObject> CarrierInstance(NewObject<UObject>(GetTransientPackage(), CarrierBlueprint->GeneratedClass, NAME_None, RF_Transient));
		TStrongObjectPtr<UObject> LiveSource(NewObject<UObject>(CarrierInstance.Get(), Case.BPClass, ArchetypeSubName,
			RF_Transient, ArchetypeTemplate, /*bCopyTransientsFromClassDefaults=*/ true));
		TestTrue(*FString::Printf(TEXT("[%s] LiveSource->GetArchetype() == ArchetypeTemplate"), Case.Label),
			LiveSource->GetArchetype() == ArchetypeTemplate && ArchetypeTemplate != BpCDO);
		Case.Fields->InstancedStructTagProp->SetPropertyValue_InContainer(
			Case.Fields->InstancedStructProp->ContainerPtrToValuePtr<void>(LiveSource.Get()), 225);

		int32 LivePayloadTag = 0;
		UObject* LiveStructChild = ReadStructChild(LiveSource.Get(), *Case.Fields, LivePayloadTag);
		TArray<UObject*> LiveArrayChildren = ReadArrayChildren(LiveSource.Get(), *Case.Fields);
		if (LiveStructChild) DupForbiddenAliases.Add(LiveStructChild);
		for (UObject* C : LiveArrayChildren) if (C) DupForbiddenAliases.Add(C);

		TStrongObjectPtr<UObject> DupArchetypeSub(DuplicateObject<UObject>(LiveSource.Get(), GetTransientPackage()));
		int32 DupSubPayloadTag = 0;
		UObject* DupSubStructChild = DupArchetypeSub.IsValid() ? ReadStructChild(DupArchetypeSub.Get(), *Case.Fields, DupSubPayloadTag) : nullptr;
		TArray<UObject*> DupSubArrayChildren = DupArchetypeSub.IsValid() ? ReadArrayChildren(DupArchetypeSub.Get(), *Case.Fields) : TArray<UObject*>();

		if (TestNotNull(*FString::Printf(TEXT("[%s] DuplicateObject(LiveSource) instance created"), Case.Label), DupArchetypeSub.Get()))
		{
			TestEqual(*FString::Printf(TEXT("[%s] DuplicateObject(LiveSource) InstancedStructVal.PayloadTag"), Case.Label), DupSubPayloadTag, 225);
			if (TestNotNull(*FString::Printf(TEXT("[%s] DuplicateObject(LiveSource) InstancedStructVal.SubObj non-null"), Case.Label), DupSubStructChild))
			{
				TestTrue(*FString::Printf(TEXT("[%s] DuplicateObject(LiveSource) InstancedStructVal.SubObj unaliased and Outer == DupArchetypeSub"), Case.Label),
					!DupForbiddenAliases.Contains(DupSubStructChild) && DupSubStructChild->GetOuter() == DupArchetypeSub.Get());
				TestEqual(*FString::Printf(TEXT("[%s] DuplicateObject(LiveSource) InstancedStructVal.SubObj TagValue"), Case.Label),
					SubTagProp->GetPropertyValue_InContainer(DupSubStructChild), 200);
			}

			if (TestEqual(*FString::Printf(TEXT("[%s] DuplicateObject(LiveSource) InstancedArrayVal count"), Case.Label), DupSubArrayChildren.Num(), 3))
			{
				for (int32 Idx = 0; Idx < 3; ++Idx)
				{
					UObject* Elem = DupSubArrayChildren[Idx];
					if (TestNotNull(*FString::Printf(TEXT("[%s] DuplicateObject(LiveSource) InstancedArrayVal[%d] non-null"), Case.Label, Idx), Elem))
					{
						TestTrue(*FString::Printf(TEXT("[%s] DuplicateObject(LiveSource) InstancedArrayVal[%d] unaliased and Outer == DupArchetypeSub"), Case.Label, Idx),
							!DupForbiddenAliases.Contains(Elem) && Elem->GetOuter() == DupArchetypeSub.Get());
						TestEqual(*FString::Printf(TEXT("[%s] DuplicateObject(LiveSource) InstancedArrayVal[%d] TagValue"), Case.Label, Idx),
							SubTagProp->GetPropertyValue_InContainer(Elem), 201 + Idx);
					}
				}
			}
		}

		// 3) Mutating NewInst and DupInst must never pollute ArchetypeTemplate or BpCDO
		if (NewStructChild)
		{
			SubTagProp->SetPropertyValue_InContainer(NewStructChild, 999);
		}
		if (NewArrayChildren.Num() == 3 && NewArrayChildren[0])
		{
			SubTagProp->SetPropertyValue_InContainer(NewArrayChildren[0], 991);
			FScriptArrayHelper(Case.Fields->InstancedArrayProp,
				Case.Fields->InstancedArrayProp->ContainerPtrToValuePtr<void>(NewInst.Get())).RemoveValues(2, 1);
		}
		if (DupStructChild)
		{
			SubTagProp->SetPropertyValue_InContainer(DupStructChild, 777);
		}
		if (DupArrayChildren.Num() == 3 && DupArrayChildren[0])
		{
			SubTagProp->SetPropertyValue_InContainer(DupArrayChildren[0], 771);
		}

		int32 CheckTplPayload = 0;
		UObject* CheckTplStructSub = ReadStructChild(ArchetypeTemplate, *Case.Fields, CheckTplPayload);
		TArray<UObject*> CheckTplArr = ReadArrayChildren(ArchetypeTemplate, *Case.Fields);
		TestTrue(*FString::Printf(TEXT("[%s] ArchetypeTemplate unpolluted after instance mutations"), Case.Label),
			CheckTplPayload == 220 && CheckTplStructSub == TplStructChild
			&& SubTagProp->GetPropertyValue_InContainer(CheckTplStructSub) == 200
			&& CheckTplArr.Num() == 3
			&& SubTagProp->GetPropertyValue_InContainer(CheckTplArr[0]) == 201
			&& SubTagProp->GetPropertyValue_InContainer(CheckTplArr[2]) == 203);

		int32 CheckCdoPayload = 0;
		UObject* CheckCdoStructSub = ReadStructChild(BpCDO, *Case.Fields, CheckCdoPayload);
		TArray<UObject*> CheckCdoArr = ReadArrayChildren(BpCDO, *Case.Fields);
		TestTrue(*FString::Printf(TEXT("[%s] Blueprint CDO unpolluted after instance mutations"), Case.Label),
			CheckCdoPayload == 110 && CheckCdoStructSub == CdoStructChild
			&& SubTagProp->GetPropertyValue_InContainer(CheckCdoStructSub) == 100
			&& CheckCdoArr.Num() == 2
			&& SubTagProp->GetPropertyValue_InContainer(CheckCdoArr[0]) == 101);

		// 4) CollectGarbage safety while rooted and full collection after release
		TArray<TWeakObjectPtr<UObject>> TrackedWeakRefs;
		TrackedWeakRefs.Add(NewInst.Get());
		if (NewStructChild) TrackedWeakRefs.Add(NewStructChild);
		for (UObject* Elem : ReadArrayChildren(NewInst.Get(), *Case.Fields))
		{
			if (Elem) TrackedWeakRefs.Add(Elem);
		}
		if (DupInst.IsValid()) TrackedWeakRefs.Add(DupInst.Get());
		if (DupStructChild) TrackedWeakRefs.Add(DupStructChild);
		for (UObject* Elem : DupArrayChildren)
		{
			if (Elem) TrackedWeakRefs.Add(Elem);
		}

		if (DupArchetypeSub.IsValid()) TrackedWeakRefs.Add(DupArchetypeSub.Get());
		if (DupSubStructChild) TrackedWeakRefs.Add(DupSubStructChild);
		for (UObject* Elem : DupSubArrayChildren)
		{
			if (Elem) TrackedWeakRefs.Add(Elem);
		}

		CollectGarbage(RF_NoFlags, true);
		for (const TWeakObjectPtr<UObject>& Ref : TrackedWeakRefs)
		{
			TestTrue(*FString::Printf(TEXT("[%s] Instance and instanced subobjects survive GC while rooted"), Case.Label),
				Ref.IsValid());
		}

		NewStructChild = nullptr;
		NewArrayChildren.Empty();
		LiveStructChild = nullptr;
		LiveArrayChildren.Empty();
		DupStructChild = nullptr;
		DupArrayChildren.Empty();
		DupSubStructChild = nullptr;
		DupSubArrayChildren.Empty();
		DupForbiddenAliases.Empty();
		ForbiddenAliases.Empty();

		NewInst.Reset();
		DupInst.Reset();
		DupArchetypeSub.Reset();
		LiveSource.Reset();
		CarrierInstance.Reset();
		CollectGarbage(RF_NoFlags, true);

		for (const TWeakObjectPtr<UObject>& Ref : TrackedWeakRefs)
		{
			TestFalse(*FString::Printf(TEXT("[%s] Instance and instanced subobjects are collected after release"), Case.Label),
				Ref.IsValid());
		}
		TestTrue(*FString::Printf(TEXT("[%s] ArchetypeTemplate and CDO remain valid after GC"), Case.Label),
			IsValid(ArchetypeTemplate) && IsValid(TplStructChild) && IsValid(BpCDO) && IsValid(CdoStructChild));
	}

	return !HasAnyErrors();
}

#endif
