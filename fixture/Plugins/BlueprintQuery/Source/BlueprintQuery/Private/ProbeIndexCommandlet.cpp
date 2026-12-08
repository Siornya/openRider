#include "ProbeIndexCommandlet.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "K2Node_CallFunction.h"
#include "K2Node_Event.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Serialization/JsonSerializer.h"
#include "SourceCodeNavigation.h"
#include "UObject/SavePackage.h"

namespace {
using FObject = TSharedPtr<FJsonObject>;
using FValues = TArray<TSharedPtr<FJsonValue>>;

bool CreateFixture(const TCHAR* Label, UClass* Parent, UClass* Target, bool bTypeOnly) {
	const FString Name = FString(TEXT("BP_")) + Label;
	const FString Path = TEXT("/Game/ProbeFixtures/") + Name;
	// An explicit fixture run only creates new packages.
	if (FPackageName::DoesPackageExist(Path)) {
		UE_LOG(LogTemp, Display, TEXT("Keeping existing fixture: %s"), *Path);
		return true;
	}
	UPackage* Package = CreatePackage(*Path);
	UBlueprint* BP = FKismetEditorUtilities::CreateBlueprint(
	    Parent, Package, *Name, BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
	if (!BP) {
		return false;
	}
	if (bTypeOnly) {
		FEdGraphPinType Pin;
		Pin.PinCategory = UEdGraphSchema_K2::PC_Object;
		Pin.PinSubCategoryObject = Target;
		if (!FBlueprintEditorUtils::AddMemberVariable(BP, TEXT("TargetOnly"), Pin)) {
			return false;
		}
	} else {
		UEdGraph* Graph = FBlueprintEditorUtils::FindEventGraph(BP);
		UFunction* Function = Parent->FindFunctionByName(TEXT("ApplyEffect"));
		if (!Graph || !Function) {
			return false;
		}
		FGraphNodeCreator<UK2Node_CallFunction> Creator(*Graph);
		UK2Node_CallFunction* Node = Creator.CreateNode();
		Node->SetFromFunction(Function);
		Creator.Finalize();
		const FName EventName = TEXT("ReceiveBeginPlay");
		UK2Node_Event* Event = FBlueprintEditorUtils::FindOverrideForFunction(BP, AActor::StaticClass(), EventName);
		if (!Event) {
			int32 Y = 0;
			Event = FKismetEditorUtilities::AddDefaultEventNode(BP, Graph, EventName, AActor::StaticClass(), Y);
		}
		if (!Event || !Graph->GetSchema()->TryCreateConnection(Event->FindPin(UEdGraphSchema_K2::PN_Then),
		                                                       Node->FindPin(UEdGraphSchema_K2::PN_Execute)))
			return false;
		Node->NodePosX = Event->NodePosX + 320;
		Node->NodePosY = Event->NodePosY;
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(BP);
	}
	FKismetEditorUtilities::CompileBlueprint(BP);
	if (BP->Status == BS_Error) {
		return false;
	}
	const FString File = FPackageName::LongPackageNameToFilename(Path, FPackageName::GetAssetPackageExtension());
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	return UPackage::SavePackage(Package, BP, *File, Args);
}

bool ExportIndex(const FString& Output) {
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
	Registry.ScanPathsSynchronous({TEXT("/Game")}, true);
	FARFilter Filter;
	Filter.PackagePaths.Add(TEXT("/Game"));
	Filter.ClassPaths.Add(UBlueprint::StaticClass()->GetClassPathName());
	Filter.bRecursivePaths = true;
	Filter.bRecursiveClasses = true;
	TArray<FAssetData> Assets;
	Registry.GetAssets(Filter, Assets);
	FValues Calls;
	for (const FAssetData& Asset : Assets) {
		UBlueprint* BP = Cast<UBlueprint>(Asset.GetAsset());
		if (!BP) {
			UE_LOG(LogTemp, Error, TEXT("Could not load %s"), *Asset.GetObjectPathString());
			return false;
		}
		TArray<UEdGraph*> Graphs;
		BP->GetAllGraphs(Graphs);
		for (UEdGraph* Graph : Graphs) {
			if (!Graph) continue;
			for (UEdGraphNode* Raw : Graph->Nodes) {
				const UK2Node_CallFunction* Node = Cast<UK2Node_CallFunction>(Raw);
				if (!Node) continue;
				const UFunction* Function = Node->GetTargetFunction();
				if (!Function) {
					UE_LOG(LogTemp, Error, TEXT("Unresolved call in %s"), *BP->GetPathName());
					return false;
				}
				UClass* Owner = Function->GetOwnerClass();
				if (!Owner->HasAnyClassFlags(CLASS_Native)) continue;
				auto Row = MakeShared<FJsonObject>();
				Row->SetStringField(TEXT("owner"), Owner->GetPathName());
				Row->SetStringField(TEXT("member"), Function->GetName());
				Row->SetStringField(TEXT("asset"), BP->GetPathName());
				Row->SetStringField(TEXT("graph"), Graph->GraphGuid.ToString());
				Row->SetStringField(TEXT("node"), Node->NodeGuid.ToString());
				Calls.Add(MakeShared<FJsonValueObject>(Row));
			}
		}
	}
	FValues Owners;
	for (TObjectIterator<UClass> It; It; ++It) {
		UClass* Class = *It;
		if (!Class->HasAnyClassFlags(CLASS_Native)) continue;
		const FString RelativeHeader = Class->GetMetaData(TEXT("ModuleRelativePath"));
		if (RelativeHeader.IsEmpty()) continue;
		FString Header;
		if (!FSourceCodeNavigation::FindClassHeaderPath(Class, Header)) continue;
		auto Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("owner"), Class->GetPathName());
		Row->SetStringField(TEXT("cpp"), FString(Class->GetPrefixCPP()) + Class->GetName());
		Row->SetStringField(TEXT("header"), FPaths::ConvertRelativePathToFull(Header));
		FValues Members;
		for (TFieldIterator<UFunction> Fn(Class, EFieldIteratorFlags::ExcludeSuper); Fn; ++Fn) {
			Members.Add(MakeShared<FJsonValueString>(Fn->GetName()));
		}
		Row->SetArrayField(TEXT("members"), Members);
		Owners.Add(MakeShared<FJsonValueObject>(Row));
	}
	const FString Content = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir());
	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *Content, TEXT("*.uasset"), true, false);
	auto Manifest = MakeShared<FJsonObject>();
	for (FString File : Files) {
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *File)) return false;
		FPaths::MakePathRelativeTo(File, *Content);
		Manifest->SetNumberField(File, FCrc::MemCrc32(Bytes.GetData(), Bytes.Num()));
	}
	auto Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("version"), 1);
	Root->SetStringField(TEXT("project"), FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath()));
	Root->SetObjectField(TEXT("manifest"), Manifest);
	Root->SetArrayField(TEXT("owners"), Owners);
	Root->SetArrayField(TEXT("calls"), Calls);
	FString Text;
	return FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Text)) &&
	       FFileHelper::SaveStringToFile(Text, *Output, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
} // namespace

int32 UProbeIndexCommandlet::Main(const FString& Params) {
	if (FParse::Param(*Params, TEXT("CreateFixtures"))) {
		UClass* Target = LoadClass<AActor>(nullptr, TEXT("/Script/Probe.ProbeTarget"));
		UClass* Other = LoadClass<AActor>(nullptr, TEXT("/Script/Probe.ProbeOther"));
		if (!Target || !Other) return 1;
		return CreateFixture(TEXT("A"), Target, Target, false) && CreateFixture(TEXT("B"), Target, Target, false) &&
		               CreateFixture(TEXT("C"), AActor::StaticClass(), Target, true) &&
		               CreateFixture(TEXT("D"), Other, Target, false)
		           ? 0
		           : 1;
	}
	FString Output;
	return FParse::Value(*Params, TEXT("Output="), Output) && ExportIndex(Output) ? 0 : 1;
}
