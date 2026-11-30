#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "ParityWorld.generated.h"

class AParityTerrain;
class AParityPlacedActor;
class AParityPlayer;
class UTexture2D;
struct FParitySnapshot;
class FJsonObject;

USTRUCT(BlueprintType)
struct FParityTarget
{
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly) FString RefKey;
    UPROPERTY(BlueprintReadOnly) FString BaseKey;
    UPROPERTY(BlueprintReadOnly) FString OwnerKey;
    UPROPERTY(BlueprintReadOnly) FString DisplayName;
    UPROPERTY(BlueprintReadOnly) FString Action;
    UPROPERTY(BlueprintReadOnly) FString PromptAction;
    UPROPERTY(BlueprintReadOnly) FString DestinationCell;
    UPROPERTY(BlueprintReadOnly) FVector Location = FVector::ZeroVector;
    UPROPERTY(BlueprintReadOnly) float Radius = 30.f;
    UPROPERTY(BlueprintReadOnly) float Weight = 0.f;
    UPROPERTY(BlueprintReadOnly) int32 Value = 0;
    UPROPERTY(BlueprintReadOnly) int32 BookSkillIndex = INDEX_NONE;
    UPROPERTY(BlueprintReadOnly) FString BookSourceEditorId;
    UPROPERTY(BlueprintReadOnly) bool bHasItemMetadata = false;
};

UCLASS()
class OBLIVIONPARITY_API AParityWorld : public AActor
{
    GENERATED_BODY()
public:
    AParityWorld();
    virtual void Tick(float DeltaSeconds) override;
    UPROPERTY(BlueprintReadOnly) FString CurrentCellKey;
    UPROPERTY(BlueprintReadOnly) FString CurrentWorldspaceKey;
    UFUNCTION(BlueprintPure) bool CanLoadCell(const FString& CellKey) const;
    bool CanLoadSnapshotCell(const FParitySnapshot& Snapshot) const;
    UFUNCTION(BlueprintCallable) FTransform LoadCell(const FString& CellKey, bool bCaptureActorState = true);
    UFUNCTION(BlueprintPure) bool WasLastCellLoadSuccessful() const { return bLastCellLoadSucceeded; }
    AParityPlacedActor* FindPlacedActor(const FString& RefKey) const;
    bool CapturePlacedActors();
    void SetSourcedActorFailureModeForScenario(int32 Mode);
    void RunAloysScheduleScenario(const FString& Phase, const FString& ReportFile);
    UFUNCTION(BlueprintPure) TArray<FParityTarget> GetTargets() const { return Targets; }
    UFUNCTION(BlueprintCallable) bool TraceTarget(FVector Start, FVector End, FParityTarget& Out) const;
    UFUNCTION(BlueprintCallable) bool ActivateTarget(const FParityTarget& Target, FTransform& OutArrival);
    bool ActivateSourcedTalk(const FParityTarget& Target);
    AParityTerrain* GetTerrain() const { return Terrain; }
    UTexture2D* GetAppleDiffuseTexture() const { return AppleDiffuseTexture; }
    UTexture2D* GetCheeseDiffuseTexture() const { return CheeseDiffuseTexture; }
private:
    // Only the explicitly named training-controls scenario may inject target fixtures.
    // Successful public interaction is covered through the loaded source actor route.
    friend void RunParityTrainingScenario(AParityPlayer& Player,const FString& Phase,const FString& ReportFile);
    UPROPERTY() TObjectPtr<AParityTerrain> Terrain;
    UPROPERTY(Transient) TObjectPtr<UTexture2D> AppleDiffuseTexture;
    UPROPERTY(Transient) TObjectPtr<UTexture2D> CheeseDiffuseTexture;
    UPROPERTY() TArray<TObjectPtr<UActorComponent>> BuiltComponents;
    UPROPERTY() TArray<FParityTarget> Targets;
    UPROPERTY() TArray<TObjectPtr<AParityPlacedActor>> SourcedActors;
    UPROPERTY(Transient) TObjectPtr<AParityPlacedActor> PendingSourcedActor;
    UPROPERTY(Transient) TObjectPtr<AActor> AloysActor;
    UPROPERTY(Transient) TObjectPtr<AActor> AloysMarker;
    bool bAloysRuntimeEnabled = false;
    bool bAloysPackageDataReady = false;
    bool bCollectAloysEvaluationSamples = false;
    bool bUseRecordedAloysDrawsAtNextEvaluation = false;
    TArray<int32> PendingAloysRecordedDraws;
    FString AloysPackageDataError;
    TSharedPtr<FJsonObject> AloysPackageSource;
    TArray<double> AloysDistanceThresholds;
    struct FAloysEvaluationSample
    {
        FString Trigger;
        int32 Weekday = 0;
        int32 MinuteOfDay = 0;
        float WorldSeconds = 0.f;
        FString PackageForm;
        bool bUsedRecordedRandomDraws = false;
        int32 RandomDrawsConsumed = 0;
        TArray<int32> RecordedRandomDraws;
        double DistanceArgumentTES = 0.0;
    };
    TArray<FAloysEvaluationSample> AloysEvaluationSamples;
    int32 LastAloysMinute = -1;
    int32 LastAloysWeekday = -1;
    TMap<FString, int32> LastAloysQuestStages;
    TArray<bool> LastAloysScheduleActivity;
    FString LastAloysActorCell;
    FString LastAloysMarkerCell;
    FString LastAloysPlayerCell;
    double LastAloysDistanceTES = -1.0;
    bool bLastCellLoadSucceeded = false;
    int32 SourcedActorFailureModeForScenario = 0;
    TSet<FString> AtlasVisualDoorRefs;
    void ClearCell();
    void AddBox(FVector Center, FVector Size, bool bCollision = true, bool bVisible = true);
    void AddTarget(const FParityTarget& Target, FVector Size);
    bool AddAppleVisualTarget(const FParityTarget& Target, const FRotator& Rotation = FRotator::ZeroRotator, float SourceScale = 1.f);
    bool AddCheeseVisualTarget(const FParityTarget& Target, const FRotator& Rotation, float SourceScale);
    FTransform BuildAdrian();
    FTransform BuildStreet();
    FTransform BuildControlCell(const FString& CellKey);
    FTransform BuildMuseumInspection();
    FTransform BuildAtlasCell(const FString& Cell);
    bool LoadAtlasGeometry(const FString& Cell);
    bool LoadAtlasMeshFile(const FString& Cell, const FString& File, bool bItem);
    void LoadAtlasItems(const FString& Cell);
    bool LoadAtlasTrainers(const FString& Cell);
    bool LoadAtlasActors(const FString& Cell);
    bool PrepareSourcedPlacedActor(const FString& Cell);
    bool SpawnSourcedPlacedActor(const FString& Cell);
    bool ActivateMuseumTarget(const FParityTarget& Target);
    bool AddAloysScheduleReferences();
    bool CaptureAloysActor();
    bool EvaluateAloysSchedule(const FString& EventName);
};
