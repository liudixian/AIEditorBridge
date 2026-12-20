#include "BridgeSnapshot.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Engine/Level.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInterface.h"
#include "Materials/Material.h"
#include "MaterialShared.h"
#include "Misc/App.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraEmitter.h"
#include "NiagaraScript.h"
#include "NiagaraMeshRendererProperties.h"
#include "NiagaraSimCache.h"
#include "Serialization/JsonSerializer.h"
#include "RHI.h"

namespace AgentBridge
{
namespace
{
TSharedPtr<FJsonValue> Item(const FObject& Object) { return MakeShared<FJsonValueObject>(Object); }
void SetVec(const FObject& Object, const TCHAR* Key, FVector Vector)
{
    FArray Numbers;
    for(int32 N=0; N<3; ++N) Numbers.Add(MakeShared<FJsonValueNumber>(FMath::RoundToDouble(Vector[N]*1000.)/1000.));
    Object->SetArrayField(Key,Numbers);
}
FString Path(const UObject* Obj) { return IsValid(Obj) ? Obj->GetPathName() : FString(); }

FObject ScriptInfo(UNiagaraScript* Script)
{
    auto Entry=MakeShared<FJsonObject>();
    Entry->SetStringField(TEXT("script"),Script->GetName());
    Entry->SetStringField(TEXT("usage"),UEnum::GetValueAsString(Script->GetUsage()));
    const auto& VM=Script->GetVMExecutableData();
    Entry->SetNumberField(TEXT("status_id"),int(VM.LastCompileStatus));
    Entry->SetStringField(TEXT("compile"),UEnum::GetValueAsString(VM.LastCompileStatus));
    if(!VM.ErrorMsg.IsEmpty()) Entry->SetStringField(TEXT("error"),VM.ErrorMsg.Left(2400));
    return Entry;
}
}

FString OutputDirectory()
{
    FString Id;
    if(!FParse::Value(FCommandLine::Get(),TEXT("ABRun="),Id)||Id.IsEmpty()||Id.Len()>80)return {};
    for(TCHAR C:Id)
        if(!FChar::IsAlnum(C)&&C!='-'&&C!='_')return {};
    return FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()/TEXT("AIfactory/AgentBridge/Runs")/Id);
}

FObject Header(const FString& Mode)
{
    auto Info=MakeShared<FJsonObject>();
    Info->SetNumberField(TEXT("schema"),1);
    Info->SetStringField(TEXT("mode"),Mode);
    Info->SetStringField(TEXT("engine"),FEngineVersion::Current().ToString());
    Info->SetStringField(TEXT("utc"),FDateTime::UtcNow().ToIso8601());
    Info->SetNumberField(TEXT("pid"),FPlatformProcess::GetCurrentProcessId());
    return Info;
}

bool Write(const FObject& Value,const FString& Directory,const FString& Name)
{
    if(Directory.IsEmpty())return false;
    IFileManager& Files=IFileManager::Get();
    if(!Files.MakeDirectory(*Directory,true))return false;
    FString Text;
    auto Writer=TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
    if(!FJsonSerializer::Serialize(Value.ToSharedRef(),Writer))return false;
    const FString Dest=Directory/Name;
    const FString Temp=Dest+TEXT(".tmp");
    return FFileHelper::SaveStringToFile(Text,*Temp,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
        && Files.Move(*Dest,*Temp,true,false,false,true);
}

FObject ProbeMaterial(UMaterialInterface* Interface)
{
    auto Info=MakeShared<FJsonObject>();
    Info->SetStringField(TEXT("path"),Path(Interface));
    if(!Interface)return Info;
    auto* Base=Interface->GetMaterial();
    Info->SetStringField(TEXT("master"),Path(Base));
    Info->SetStringField(TEXT("resource"),TEXT("unavailable"));
    if(!FApp::CanEverRender()||!Base)return Info;
    auto* Resource=Interface->GetMaterialResource(GMaxRHIShaderPlatform);
    Info->SetBoolField(TEXT("via_master"),Resource==nullptr);
    if(!Resource)Resource=Base->GetMaterialResource(GMaxRHIShaderPlatform);
    if(!Resource)return Info;
    const auto& Errors=Resource->GetCompileErrors();
    if(!Errors.IsEmpty())Info->SetStringField(TEXT("error"),Errors[0].Left(1000));
    Info->SetStringField(TEXT("resource"),!Errors.IsEmpty()?TEXT("error"):
        (!Resource->IsCompilationFinished()?TEXT("pending"):
        (Resource->GetGameThreadShaderMap()?TEXT("shader_map"):TEXT("no_shader_map"))));
    return Info;
}

FObject System(UNiagaraSystem* Value,bool bRuntime)
{
    auto Info=MakeShared<FJsonObject>();
    Info->SetStringField(TEXT("asset"),Path(Value));
    if(!IsValid(Value))return Info;
    if(bRuntime)
    {
        Info->SetBoolField(TEXT("valid"),Value->IsValid());
        Info->SetBoolField(TEXT("ready"),Value->IsReadyToRun());
        Info->SetBoolField(TEXT("compiling"),Value->HasOutstandingCompilationRequests());
    }
    FArray Params,Emitters,Scripts;
    TArray<FNiagaraVariable> Vars;
    Value->GetExposedParameters().GetUserParameters(Vars);
    for(const auto& Var:Vars) Params.Add(MakeShared<FJsonValueString>(Var.GetName().ToString()));
    Info->SetArrayField(TEXT("user_parameters"),Params);
    if(auto* Script=Value->GetSystemSpawnScript())Scripts.Add(Item(ScriptInfo(Script)));
    if(auto* Script=Value->GetSystemUpdateScript())Scripts.Add(Item(ScriptInfo(Script)));
    Info->SetArrayField(TEXT("system_scripts"),Scripts);
    for(const auto& Handle:Value->GetEmitterHandles())
    {
        auto E=MakeShared<FJsonObject>();
        E->SetStringField(TEXT("name"),Handle.GetName().ToString());
        E->SetBoolField(TEXT("enabled"),Handle.GetIsEnabled());
        if(auto* Data=Handle.GetEmitterData())
        {
            E->SetStringField(TEXT("target"),Data->SimTarget==ENiagaraSimTarget::GPUComputeSim?TEXT("GPU"):TEXT("CPU"));
            E->SetBoolField(TEXT("local"),Data->bLocalSpace);
            FArray Renderers,Details;
            for(auto* Renderer:Data->GetRenderers())
            {
                if(!Renderer)continue;
                auto R=MakeShared<FJsonObject>();
                R->SetStringField(TEXT("class"),Renderer->GetClass()->GetName());
                R->SetBoolField(TEXT("enabled"),Renderer->GetIsEnabled());
                if(auto* Mesh=Cast<UNiagaraMeshRendererProperties>(Renderer))
                {
                    R->SetBoolField(TEXT("shadow"),Mesh->bCastShadows);
                    FArray Meshes,Mats;
                    for(const auto& Entry:Mesh->Meshes)Meshes.Add(MakeShared<FJsonValueString>(Path(Entry.Mesh)));
                    for(const auto& Entry:Mesh->OverrideMaterials)Mats.Add(MakeShared<FJsonValueString>(Path(Entry.ExplicitMat)));
                    R->SetArrayField(TEXT("meshes"),Meshes);
                    R->SetArrayField(TEXT("overrides"),Mats);
                }
                Renderers.Add(Item(R));
            }
            E->SetArrayField(TEXT("renderers"),Renderers);
            TArray<UNiagaraScript*> List;
            Data->GetScripts(List,false);
            for(auto* Script:List)if(Script)Details.Add(Item(ScriptInfo(Script)));
            E->SetArrayField(TEXT("scripts"),Details);
        }
        else E->SetStringField(TEXT("target"),TEXT("nonstandard"));
        Emitters.Add(Item(E));
    }
    Info->SetArrayField(TEXT("emitters"),Emitters);
    return Info;
}

FObject Scene(UWorld* World,bool bRuntime)
{
    auto Info=Header(bRuntime?TEXT("play"):TEXT("scene"));
    if(!World)return Info;
    Info->SetStringField(TEXT("map"),World->GetOutermost()->GetName());
    auto Systems=MakeShared<FJsonObject>();
    auto Materials=MakeShared<FJsonObject>();
    FArray Actors;
    for(TActorIterator<AActor> It(World);It;++It)
    {
        auto* Actor=*It;
        auto A=MakeShared<FJsonObject>();
        A->SetStringField(TEXT("id"),Actor->GetName());
        if(const ULevel* Level=Actor->GetLevel(); Level && Level!=World->PersistentLevel)
            A->SetStringField(TEXT("level"),Level->GetOutermost()->GetName());
        A->SetStringField(TEXT("label"),Actor->GetActorNameOrLabel());
        A->SetStringField(TEXT("class"),Actor->GetClass()->GetPathName());
        A->SetBoolField(TEXT("hidden"),Actor->IsHidden());
        SetVec(A,TEXT("location"),Actor->GetActorLocation());
        SetVec(A,TEXT("rotation"),Actor->GetActorRotation().Euler());
        SetVec(A,TEXT("scale"),Actor->GetActorScale3D());
        FArray Parts;
        TInlineComponentArray<UPrimitiveComponent*> Components(Actor);
        for(auto* C:Components)
        {
            if(!IsValid(C))continue;
            auto P=MakeShared<FJsonObject>();
            P->SetStringField(TEXT("id"),C->GetName());
            P->SetStringField(TEXT("class"),C->GetClass()->GetName());
            P->SetBoolField(TEXT("visible"),C->IsVisible());
            if(auto* FX=Cast<UNiagaraComponent>(C))
            {
                auto* Asset=FX->GetAsset();
                const FString Key=Path(Asset);
                P->SetStringField(TEXT("system"),Key);
                P->SetBoolField(TEXT("auto_activate"),FX->bAutoActivate);
                if(Asset&&!Systems->HasField(Key))Systems->SetObjectField(Key,System(Asset,bRuntime));
            }
            if(auto* Mesh=Cast<UStaticMeshComponent>(C))
            {
                P->SetStringField(TEXT("mesh"),Path(Mesh->GetStaticMesh()));
                if(auto* ISM=Cast<UInstancedStaticMeshComponent>(Mesh))
                    P->SetNumberField(TEXT("instances"),ISM->GetInstanceCount());
            }
            if(auto* Mesh=Cast<UMeshComponent>(C))
            {
                FArray Slots;
                for(auto* Mat:Mesh->GetMaterials())
                {
                    const FString Key=Path(Mat);
                    Slots.Add(MakeShared<FJsonValueString>(Key));
                    if(Mat&&!Materials->HasField(Key))Materials->SetObjectField(Key,ProbeMaterial(Mat));
                }
                P->SetArrayField(TEXT("materials"),Slots);
            }
            Parts.Add(Item(P));
        }
        A->SetArrayField(TEXT("parts"),Parts);
        Actors.Add(Item(A));
    }
    Info->SetNumberField(TEXT("actor_count"),Actors.Num());
    Info->SetArrayField(TEXT("actors"),Actors);
    Info->SetObjectField(TEXT("systems"),Systems);
    Info->SetObjectField(TEXT("materials"),Materials);
    return Info;
}

FArray Observe(UWorld* World,bool bReadback,const FString& Filter)
{
    FArray Observations;
    int32 Remaining=4;
    for(TActorIterator<AActor> It(World);It;++It)
    {
        TInlineComponentArray<UNiagaraComponent*> Components(*It);
        for(auto* C:Components)
        {
            if(!IsValid(C))continue;
            auto* Asset=C->GetAsset();
            const FString Key=Path(Asset);
            if(!Filter.IsEmpty()&&!Key.Contains(Filter))continue;
            auto O=MakeShared<FJsonObject>();
            Observations.Add(Item(O));
            O->SetStringField(TEXT("actor"),It->GetName());
            O->SetStringField(TEXT("component"),C->GetName());
            O->SetStringField(TEXT("asset"),Key);
            O->SetBoolField(TEXT("active"),C->IsActive());
            O->SetBoolField(TEXT("completed"),C->IsComplete());
            O->SetBoolField(TEXT("paused"),C->IsPaused());
            O->SetBoolField(TEXT("visible"),C->IsVisible()&&!It->IsHidden());
            O->SetBoolField(TEXT("registered"),C->IsRegistered());
            O->SetBoolField(TEXT("shadow"),C->CastShadow);
            if(!Asset)continue;
            O->SetBoolField(TEXT("valid"),Asset->IsValid());
            O->SetBoolField(TEXT("ready"),Asset->IsReadyToRun());
            O->SetBoolField(TEXT("compiling"),Asset->HasOutstandingCompilationRequests());
            bool bHasCount=false;
            const int32 Configured=C->GetVariableInt(TEXT("User.ParticleCount"),bHasCount);
            if(bHasCount)O->SetNumberField(TEXT("user_particle_count"),Configured);
            if(!bReadback||!C->IsActive()||!Asset->IsReadyToRun()||C->IsComplete())continue;
            if(--Remaining<0){ O->SetStringField(TEXT("readback"),TEXT("budget")); continue; }
            // A synchronous one-frame sim cache is deliberately opt-in and excluded from perf samples.
            auto* Cache=NewObject<UNiagaraSimCache>(GetTransientPackage());
            FNiagaraSimCacheCreateParameters Params;
            Params.bAllowDataInterfaceCaching=false;
            Params.bAllowRebasing=false;
            if(!Cache->BeginWrite(Params,C)){O->SetStringField(TEXT("readback"),TEXT("begin_failed"));continue;}
            const bool Written=Cache->WriteFrame(C);
            const bool Closed=Cache->EndWrite(false);
            if(!Written||!Closed||Cache->GetNumFrames()<1)
            {
                O->SetStringField(TEXT("readback"),TEXT("empty"));continue;
            }
            FArray Counts;
            int32 Total=0;
            const auto Names=Cache->GetEmitterNames();
            for(int32 I=0;I<Names.Num();++I)
            {
                auto R=MakeShared<FJsonObject>();
                const int32 N=Cache->GetEmitterNumInstances(I,0);
                R->SetStringField(TEXT("name"),Names[I].ToString());
                R->SetNumberField(TEXT("count"),N);Total+=N;
                if(N>0)
                {
                    TArray<FVector> V;
                    Cache->ReadVectorAttribute(V,TEXT("Velocity"),Names[I],0);
                    double Sum=0,Peak=0;
                    int32 Invalid=0;
                    for(const auto& P:V)
                    {
                        if(P.ContainsNaN()){++Invalid;continue;}
                        const double Speed=P.Size();
                        Sum+=Speed;Peak=FMath::Max(Peak,Speed);
                    }
                    if(V.Num()>Invalid)
                    {
                        R->SetNumberField(TEXT("mean_speed"),Sum/(V.Num()-Invalid));
                        R->SetNumberField(TEXT("peak_speed"),Peak);
                    }
                    if(Invalid)R->SetNumberField(TEXT("invalid_velocity"),Invalid);
                    TArray<FVector> Points;
                    Cache->ReadPositionAttribute(Points,TEXT("Position"),Names[I],false,0);
                    FBox Bounds(ForceInit);
                    FVector Center=FVector::ZeroVector;
                    int32 Valid=0;
                    for(const auto& Point:Points)
                    {
                        if(Point.ContainsNaN())continue;
                        Bounds+=Point;
                        Center+=Point;
                        ++Valid;
                    }
                    if(Valid>0)
                    {
                        SetVec(R,TEXT("centroid"),Center/Valid);
                        SetVec(R,TEXT("extent"),Bounds.GetExtent());
                        R->SetNumberField(TEXT("positions"),Valid);
                    }
                    if(Valid<Points.Num())R->SetNumberField(TEXT("invalid_position"),Points.Num()-Valid);
                }
                Counts.Add(Item(R));
            }
            O->SetArrayField(TEXT("emitters"),Counts);
            O->SetNumberField(TEXT("particles"),Total);
            O->SetStringField(TEXT("readback"),TEXT("sim_cache"));
        }
    }
    return Observations;
}
}
