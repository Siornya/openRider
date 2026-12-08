#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "ProbeActors.generated.h"

UCLASS()
class PROBE_API AProbeTarget : public AActor {
	GENERATED_BODY()
  public:
	UFUNCTION(BlueprintCallable, Category = "Probe")
	void ApplyEffect /* @target-declaration */ ();
};

UCLASS()
class PROBE_API AProbeOther : public AActor {
	GENERATED_BODY()
  public:
	UFUNCTION(BlueprintCallable, Category = "Probe")
	void ApplyEffect /* @other-declaration */ ();
};
