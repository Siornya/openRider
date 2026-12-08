#pragma once

#include "Commandlets/Commandlet.h"
#include "ProbeIndexCommandlet.generated.h"

UCLASS()
class UProbeIndexCommandlet : public UCommandlet {
	GENERATED_BODY()
  public:
	virtual int32 Main(const FString& Params) override;
};
