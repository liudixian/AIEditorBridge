#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class UNiagaraSystem;
class UNiagaraComponent;

namespace AgentBridge
{
    using FObject = TSharedPtr<FJsonObject>;
    using FArray = TArray<TSharedPtr<FJsonValue>>;
    FString OutputDirectory();
    FObject Header(const FString& Mode);
    bool Write(const FObject& Value, const FString& Directory, const FString& Name);
    FObject Scene(UWorld* World, bool bRuntime);
    FObject System(UNiagaraSystem* Value, bool bRuntime);
    FArray Observe(UWorld* World, bool bReadback, const FString& Filter);
    FObject ProbeMaterial(UMaterialInterface* Interface);
}
