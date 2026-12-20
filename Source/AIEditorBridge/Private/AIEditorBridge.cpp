#include "BridgeSnapshot.h"
#include "Modules/ModuleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Editor.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "NiagaraActor.h"
#include "NiagaraSystem.h"
#include "NiagaraComponent.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

class FAIEditorBridgeModule final : public IModuleInterface
{
    FString Dir,Filter,Spawn,LiveDir,LastRequest;
    bool bLive=false,bPlay=false,bReadback=false,bSpawned=false,bFinished=false;
    int32 Warm=90,Frames=0,Frame=0,Grab=0;
    double LastPoll=-1.,LastTime=-1.,Duration=2.,Start=-1.;
    double WatchSeconds=0.,WatchStart=-1.,Interval=1.,NextSample=0.;
    double EditorStart=-1.,LastEditorTick=-1.;
    int32 ReadyFrames=0;
    bool bPublished=false;
    int32 EditorSeconds=0;
    FString EditorMap;
    FDelegateHandle Handle;
    TArray<double> Timings;
    AgentBridge::FArray Samples;
    TWeakObjectPtr<ANiagaraActor> Example;

    void Live(UWorld* World)
    {
        const double Now=FPlatformTime::Seconds();
        if(!World||Now-LastPoll<.2)return;
        LastPoll=Now;
        const FString RequestFile=LiveDir/TEXT("request.txt");
        if(!bPublished)
        {
            // Don't advertise a cold engine or answer stale requests left by a reused PID.
            if(IFileManager::Get().FileSize(*RequestFile)==32)
                FFileHelper::LoadFileToString(LastRequest,*RequestFile);
            bPublished=AgentBridge::Write(AgentBridge::Header(TEXT("live")),LiveDir,TEXT("session.json"));
            if(bPublished)UE_LOG(LogTemp,Display,TEXT("AI_BRIDGE_LIVE_READY pid=%u"),FPlatformProcess::GetCurrentProcessId());
            return;
        }
        if(IFileManager::Get().FileSize(*RequestFile)!=32)return;
        FString Id;
        if(!FFileHelper::LoadFileToString(Id,*RequestFile)||Id==LastRequest||Id.Len()!=32)return;
        for(TCHAR C:Id)if(!FChar::IsHexDigit(C))return;
        // Read-only fixed operation: no console text, user paths, code or arbitrary commands.
        auto Snapshot=AgentBridge::Scene(World,World->IsGameWorld());
        Snapshot->SetStringField(TEXT("request"),Id);
        // A reader never holds the previous response open while a new one is published.
        if(AgentBridge::Write(Snapshot,LiveDir,Id+TEXT(".json")))LastRequest=Id;
    }
    void SpawnTest(UWorld* World,APlayerCameraManager* Camera)
    {
        if(bSpawned||Spawn.IsEmpty())return;
        bSpawned=true;
        if(!FPackageName::IsValidLongPackageName(Spawn))return;
        FString Path=Spawn+TEXT(".")+FPackageName::GetLongPackageAssetName(Spawn);
        UNiagaraSystem* Asset=LoadObject<UNiagaraSystem>(nullptr,*Path);
        if(!Asset)return;
        FActorSpawnParameters Params;
        Params.ObjectFlags|=RF_Transient;
        Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        Params.Name=TEXT("AIEditorBridge_TestEmitter");
        Params.NameMode=FActorSpawnParameters::ESpawnActorNameMode::Requested;
        const FVector Location=Camera->GetCameraLocation()+Camera->GetCameraRotation().Vector()*400.;
        auto* Actor=World->SpawnActor<ANiagaraActor>(Location,FRotator::ZeroRotator,Params);
        if(!Actor)return;
        Example=Actor;
        auto* C=Actor->GetNiagaraComponent();
        C->SetAsset(Asset); C->Activate(true);
    }

    void Finish(UWorld* World)
    {
        using namespace AgentBridge;
        auto Info=Scene(World,true);
        Info->SetNumberField(TEXT("warmup_frames"),Warm);
        Info->SetNumberField(TEXT("requested_images"),Grab);
        Info->SetBoolField(TEXT("readback_requested"),bReadback);
        Info->SetNumberField(TEXT("watch_seconds"),WatchSeconds);
        Info->SetNumberField(TEXT("interval_seconds"),Interval);
        Info->SetArrayField(TEXT("samples"),Samples);
        if(!Spawn.IsEmpty())
        {
            Info->SetStringField(TEXT("test_system"),Spawn);
            Info->SetStringField(TEXT("test_actor"),Example.IsValid()?Example->GetName():FString());
        }
        FArray Ms;
        for(double Time:Timings)Ms.Add(MakeShared<FJsonValueNumber>(Time));
        Info->SetArrayField(TEXT("frame_ms"),Ms);
        const bool bOK=Write(Info,Dir,TEXT("snapshot.json"));
        UE_LOG(LogTemp,Display,TEXT("AI_BRIDGE_END written=%d measured=%d images=%d"),bOK,Timings.Num(),Grab);
        bFinished=true;
        FPlatformMisc::RequestExit(false);
    }
    void Sample(UWorld* World)
    {
        auto O=MakeShared<FJsonObject>();
        O->SetNumberField(TEXT("frame"),Frame);
        O->SetNumberField(TEXT("scene_seconds"),World->GetTimeSeconds());
        O->SetArrayField(TEXT("niagara"),AgentBridge::Observe(World,bReadback,Filter));
        Samples.Add(MakeShared<FJsonValueObject>(O));
    }
    void Tick()
    {
        if(bFinished||!GEngine||IsGarbageCollecting()||UE::IsSavingPackage())return;
        UWorld* World=GEngine->GameViewport?GEngine->GameViewport->GetWorld():nullptr;
        if(bLive)
        {
            UWorld* Current=World;
            if(GEditor&&GIsEditor)Current=GEditor->PlayWorld?GEditor->PlayWorld.Get():GEditor->GetEditorWorldContext().World();
            if(!bPublished)
            {
                if(!Current)return;
                if(GIsEditor)
                {
                    const IAssetRegistry* Registry=IAssetRegistry::Get();
                    if(!Registry||Registry->IsLoadingAssets())return;
                    const double Now=FPlatformTime::Seconds();
                    ReadyFrames=(Now-LastEditorTick<.6)?ReadyFrames+1:0;
                    LastEditorTick=Now;
                    if(ReadyFrames<18)return;
                }
                else if(!Current->HasBegunPlay())return;
            }
            if(EditorSeconds>0)
            {
                // Only close a headless worker explicitly launched with a run ID and a target map.
                // The usual -ABLive connection never requests exit, saves or changes a map.
                if(!Current||Current->GetOutermost()->GetName()!=EditorMap)return;
                const double Now=FPlatformTime::Seconds();
                if(EditorStart<0.)
                {
                    EditorStart=Now;
                    UE_LOG(LogTemp,Display,TEXT("AI_BRIDGE_EDITOR_READY seconds=%d"),EditorSeconds);
                }
                if(Now-EditorStart>=EditorSeconds)
                {
                    auto Snapshot=AgentBridge::Scene(Current,false);
                    Snapshot->SetBoolField(TEXT("editor_probe"),true);
                    Snapshot->SetNumberField(TEXT("editor_observed_s"),Now-EditorStart);
                    AgentBridge::Write(Snapshot,Dir,TEXT("snapshot.json"));
                    bFinished=true;
                    FPlatformMisc::RequestExit(false);
                    return;
                }
            }
            Live(Current);
        }
        if(!bPlay||!World||!World->IsGameWorld()||!World->HasBegunPlay())return;
        auto* PC=World->GetFirstPlayerController();
        if(!PC||!PC->PlayerCameraManager)return;
        SpawnTest(World,PC->PlayerCameraManager);
        if(++Frame<=Warm)return;
        // Measure before screenshots and GPU readback. A unique trace event brackets the actual window.
        const double Now=FPlatformTime::Seconds();
        if(Start<0){Start=Now;LastTime=Now;}
        if(Grab==0&&Now-Start<Duration)
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(AIBridge_Measure);
            if(Now>LastTime)Timings.Add(1000.*(Now-LastTime));
            LastTime=Now;
            return;
        }
        if(FScreenshotRequest::IsScreenshotRequested())return;
        // A long observation is opt-in and always follows the profiler window.
        // Use simulation time to make the duration independent of a stalled GPU readback.
        if(WatchSeconds>0. && Grab==0)
        {
            const double Sim=World->GetTimeSeconds();
            if(WatchStart<0.){WatchStart=Sim;NextSample=Sim;}
            if(Sim-WatchStart<WatchSeconds)
            {
                if(Sim>=NextSample && Samples.Num()<300)
                {
                    Sample(World);
                    NextSample+=Interval;
                    if(NextSample<=Sim)NextSample=Sim+Interval;
                }
                return;
            }
        }
        const int32 Count=FMath::Max(1,Frames);
        if(Grab>=Count)
        {
            if(Frames==0 && Frame%8!=0)return;
            Sample(World);
            Finish(World);
            return;
        }
        if(Grab==0||(Frames>0 && (Grab==Count/2 || Grab==Count-1)))Sample(World);
        const FString File=Dir/FString::Printf(TEXT("shot_%05d.png"),Grab++);
        FScreenshotRequest::RequestScreenshot(File,false,false);
    }

public:
    virtual void StartupModule() override
    {
        if(IsRunningCommandlet())return;
        const TCHAR* Args=FCommandLine::Get();
        bLive=FParse::Param(Args,TEXT("ABLive"));
        bPlay=FParse::Param(Args,TEXT("ABObserve")) && FParse::Param(Args,TEXT("game"));
        if(!bLive&&!bPlay)return;
        if(bLive)
        {
            if(GIsEditor && !bPlay && FParse::Param(Args,TEXT("ABEditorProbe")) &&
                FParse::Param(Args,TEXT("unattended")) && FParse::Param(Args,TEXT("RenderOffscreen")) &&
                FParse::Value(Args,TEXT("ABMap="),EditorMap) && FPackageName::IsValidLongPackageName(EditorMap))
            {
                Dir=AgentBridge::OutputDirectory();
                if(!Dir.IsEmpty())
                {
                    EditorSeconds=10;
                    FParse::Value(Args,TEXT("ABHold="),EditorSeconds);
                    EditorSeconds=FMath::Clamp(EditorSeconds,2,300);
                }
            }
            LiveDir=FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()/TEXT("AIfactory/AgentBridge/Live")/FString::FromInt(FPlatformProcess::GetCurrentProcessId()));
        }
        if(bPlay)
        {
            Dir=AgentBridge::OutputDirectory();
            if(Dir.IsEmpty()){bPlay=false;return;}
            bReadback=FParse::Param(Args,TEXT("ABReadback"));
            FParse::Value(Args,TEXT("ABFilter="),Filter);
            FParse::Value(Args,TEXT("ABSpawn="),Spawn);
            FParse::Value(Args,TEXT("ABWarm="),Warm);
            FParse::Value(Args,TEXT("ABFrames="),Frames);
            float Seconds=2.f;FParse::Value(Args,TEXT("ABTime="),Seconds);
            Duration=FMath::Clamp(Seconds,0.f,300.f);
            float Watch=0.f,Step=1.f;
            FParse::Value(Args,TEXT("ABWatch="),Watch);
            FParse::Value(Args,TEXT("ABInterval="),Step);
            WatchSeconds=FMath::Clamp(Watch,0.f,300.f);
            Interval=FMath::Clamp(Step,.1f,300.f);
            Frames=FMath::Clamp(Frames,0,3600);
            Warm=FMath::Clamp(Warm,1,3600);
        }
        Handle=FCoreDelegates::OnEndFrame.AddRaw(this,&FAIEditorBridgeModule::Tick);
    }
    virtual void ShutdownModule() override
    {
        if(Handle.IsValid())FCoreDelegates::OnEndFrame.Remove(Handle);
        if(!LiveDir.IsEmpty())IFileManager::Get().Delete(*(LiveDir/TEXT("session.json")),false,true,true);
    }
};
IMPLEMENT_MODULE(FAIEditorBridgeModule,AIEditorBridge)
