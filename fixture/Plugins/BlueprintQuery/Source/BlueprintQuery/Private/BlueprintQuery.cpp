#include "BlueprintEditor.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "HAL/IConsoleManager.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/FileHelper.h"
#include "Modules/ModuleManager.h"
#include "Subsystems/AssetEditorSubsystem.h"

// An explicit navigation command also works in an already running editor's console.
static void FocusNode(const TArray<FString>& Args) {
	if (Args.Num() != 3 || !GEditor) return;
	UBlueprint* BP = LoadObject<UBlueprint>(nullptr, *Args[0]);
	if (!BP) return;
	TArray<UEdGraph*> Graphs;
	BP->GetAllGraphs(Graphs);
	for (UEdGraph* Graph : Graphs) {
		if (!Graph || Graph->GraphGuid.ToString() != Args[1]) continue;
		for (UEdGraphNode* Node : Graph->Nodes) {
			if (!Node || Node->NodeGuid.ToString() != Args[2]) continue;
			FKismetEditorUtilities::BringKismetToFocusAttentionOnObject(Node);
			// Inspect the actual toolkit selection after Slate has processed the open request.
			FTSTicker::GetCoreTicker().AddTicker(
			    FTickerDelegate::CreateLambda([WeakNode = TWeakObjectPtr<UEdGraphNode>(Node),
			                                   WeakBP = TWeakObjectPtr<UBlueprint>(BP)](float) {
				    auto* Instance =
				        GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->FindEditorForAsset(WeakBP.Get(), false);
				    if (Instance && Instance->GetEditorName() == TEXT("BlueprintEditor") && WeakNode.IsValid()) {
					    auto* Editor = static_cast<FBlueprintEditor*>(Instance);
					    if (Editor->GetFocusedGraph() == WeakNode->GetGraph() &&
					        Editor->GetSelectedNodes().Contains(WeakNode.Get())) {
						    UE_LOG(LogTemp, Display, TEXT("OpenRider focused %s %s"), *WeakBP->GetPathName(),
						           *WeakNode->NodeGuid.ToString());
					    }
				    }
				    if (FParse::Param(FCommandLine::Get(), TEXT("OpenRiderVerifyFocus"))) {
					    FPlatformMisc::RequestExit(false);
				    }
				    return false;
			    }),
			    1.0f);
			return;
		}
	}
	UE_LOG(LogTemp, Warning, TEXT("OpenRider node not found in %s"), *Args[0]);
}
static FAutoConsoleCommand Focus(TEXT("OpenRider.Focus"), TEXT("Focus an exported asset, graph GUID and node GUID"),
                                 FConsoleCommandWithArgsDelegate::CreateStatic(&FocusNode));
IMPLEMENT_MODULE(FDefaultModuleImpl, BlueprintQuery)
