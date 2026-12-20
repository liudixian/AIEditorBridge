#include "AgentSnapshotCommandlet.h"
#include "BridgeSnapshot.h"
#include "FileHelpers.h"
#include "NiagaraSystem.h"
#include "Misc/PackageName.h"
#include "Engine/World.h"

UAgentSnapshotCommandlet::UAgentSnapshotCommandlet()
{
    IsClient=IsServer=false; IsEditor=LogToConsole=true;
}

int32 UAgentSnapshotCommandlet::Main(const FString& Params)
{
    using namespace AgentBridge;
    const FString Dir=OutputDirectory();
    FString Map,AssetPath;
    FParse::Value(*Params,TEXT("ABMap="),Map);
    FParse::Value(*Params,TEXT("ABSystem="),AssetPath);
    if(Dir.IsEmpty()||(Map.IsEmpty()&&AssetPath.IsEmpty()))return 2;
    FObject Result=Header(TEXT("system"));
    if(!Map.IsEmpty())
    {
        if(!FPackageName::IsValidLongPackageName(Map)||!FPackageName::DoesPackageExist(Map))return 3;
        const FString Path=FPackageName::LongPackageNameToFilename(Map,FPackageName::GetMapPackageExtension());
        UWorld* World=UEditorLoadingAndSavingUtils::LoadMap(Path);
        if(!World||World->GetOutermost()->GetName()!=Map)return 4;
        Result=Scene(World,false);
    }
    if(!AssetPath.IsEmpty())
    {
        if(!FPackageName::IsValidLongPackageName(AssetPath))return 5;
        const FString Obj=AssetPath+TEXT(".")+FPackageName::GetLongPackageAssetName(AssetPath);
        auto* Asset=LoadObject<UNiagaraSystem>(nullptr,*Obj);
        if(!Asset)return 6;
        Result->SetObjectField(TEXT("system"),System(Asset,false));
    }
    Result->SetBoolField(TEXT("static_only"),true);
    if(!Write(Result,Dir,TEXT("snapshot.json")))return 7;
    UE_LOG(LogTemp,Display,TEXT("AI_BRIDGE_SNAPSHOT mode=static written=1"));
    return 0;
}
