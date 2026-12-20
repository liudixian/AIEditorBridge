#pragma once
#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "AgentSnapshotCommandlet.generated.h"

/** Inventories an existing map and/or system without saving any UObject packages. */
UCLASS()
class UAgentSnapshotCommandlet final : public UCommandlet
{
    GENERATED_BODY()
public:
    UAgentSnapshotCommandlet();
    virtual int32 Main(const FString& Params) override;
};
