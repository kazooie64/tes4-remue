#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "ParityPlayback.generated.h"

class AParityPlayer;
struct FParityInputInterval
{
    FString Phase;
    int32 Hold = 0;
    double Seconds = 0;
    TArray<double> FrameSeconds;
    bool bRecordedFrames = false;
};
UCLASS()
class AParityPlayback : public AActor
{
    GENERATED_BODY()
public:
    AParityPlayback();
    static bool DispatchKey(AParityPlayer& InPlayer,const FKey& Button,bool bDown);
    void BeginPlayback(AParityPlayer& InPlayer, FString InMode, FString InOutput);
    virtual void Tick(float DeltaTime) override;
private:
    UPROPERTY() TObjectPtr<AParityPlayer> Player;
    FString Mode, Output;
    int32 Frame = 0, Hold = 0;
    double Elapsed = 0;
    double ReleaseElapsed = 0;
    int32 ReleaseSample = 0;
    bool bObservingRelease = false;
    bool bStarted = false;
    TArray<TSharedPtr<FJsonValue>> Frames;
    void Key(const FKey& Button, bool bDown);
    void Capture(const FString& Name);
    void Record(const FString& Edge, double Delta);
    void Finish();
    void WalkDoors(float Delta);
    void RunWaterfront(float Delta);
    void RunWaterfrontBed(float Delta);
    void WalkLandscape(float Delta);
    bool ReadTimeline();
    void RunTimeline(float Delta);
    void StartRoute();
    TArray<FParityInputInterval> Timeline;
    int32 IntervalIndex=0;
    int32 RecordedFrameIndex=0;
    double IntervalElapsed=0, TimelineHz=120;
    double StartYawDegrees = 91.67;
    int32 Leg=0, LegFrame=0, ActionFrame=0;
    bool bWalking=false, bBacking=false;
    bool bAfterReturnSettling=false;
    FString InitialCell, DestinationCell, DoorRef, ReturnRef, LegStartCell;
    FVector LegStart=FVector::ZeroVector;
    int32 BedStage=0, BedLegFrame=0, BedActionFrame=0;
    int32 BedAllocationPoint=0, BedAllocationSubstep=0, BedSaveSubstep=0;
    bool bBedWalking=false, bBedKeyHeld=false;
    FString BedTargetRef;
    TMap<FString,int32> BookChainStartAttributes;
    TMap<FString,int32> BookChainStartSkills;
    TArray<FString> BookChainStartKeys;
    bool bBookChainSourceCaptured=false;
};
