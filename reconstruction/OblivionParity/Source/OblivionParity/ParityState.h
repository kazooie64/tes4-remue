#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "GameFramework/SaveGame.h"
#include "ParityState.generated.h"

class AParityPlayer;
struct FParityTrainingOffer;
struct FParityTrainingEvaluation;
void RunParitySkillsScenario(AParityPlayer& Player, const FString& Phase, const FString& ReportFile);
void RunParityTrainingScenario(AParityPlayer& Player,const FString& Phase,const FString& ReportFile);
void RunParitySaveWriterScenario(AParityPlayer& Player,const FString& Phase,const FString& ReportFile);
void RunParityBookScenario(AParityPlayer& Player,const FString& Phase,const FString& ReportFile);

// RefKey identifies an individual world reference, even when BaseKey is shared.
USTRUCT(BlueprintType)
struct FParityItem
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadWrite) FString RefKey;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) FString BaseKey;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) FString OwnerKey;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) FString DisplayName;
};

// Stable identity and rank for one skill in the reconstructed character.
// SkillKey uses the canonical TES IV skill id; rank is the serialized skill value.
USTRUCT(BlueprintType)
struct FParitySkill
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadWrite) FString SkillKey;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Rank = 0;
};

USTRUCT(BlueprintType)
struct FParityNPC
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadWrite) FString RefKey;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) FString BaseKey;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Cell;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) FTransform Transform = FTransform::Identity;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float Health = 100.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bDead = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) FString ActivePackageKey;
};

USTRUCT(BlueprintType)
struct FParitySnapshot
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadWrite) FString PlayerCell;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) FTransform PlayerTransform = FTransform::Identity;
    // Candidate world clock and quest stages used by the isolated Aloys scheduler.
    // Existing version-1 saves load the member defaults when these fields are absent.
    UPROPERTY(EditAnywhere, BlueprintReadWrite) TMap<FString, int32> QuestStages;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 GameWeekday = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 GameMinuteOfDay = 12 * 60;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float GameClockRemainderSeconds = 0.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 ScheduleReevaluationCount = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FParityItem> Inventory;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FParitySkill> Skills;
    // Learned skill books use winning BOOK base identity rather than placed reference identity.
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 BookKnowledgeSchemaVersion = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FString> ReadSkillBookBaseKeys;
    // 0 means an older version-1 candidate save predating skill state; 1 is the keyed 21-skill schema.
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 SkillSchemaVersion = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FString> CollectedRefs;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FParityNPC> NPCs;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Level = 1;
    // Candidate-only, versioned economy fields. Old format-1 saves migrate only from the all-default shape.
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 TrainingStateSchemaVersion = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 PlayerGold = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 TrainingLevel = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 TrainingLessonsUsedThisLevel = 0;
    // Runtime-backed leveling XP; schema 0 retains older bool-only pending saves.
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 ProgressionStateSchemaVersion = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float LevelingExperiencePool = 0.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 LegacyPendingLevelAwards = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) TMap<FString, int32> Attributes;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bLevelUpPending = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bRestLevelUpOpen = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) TMap<FString, int32> LevelUpAllocations;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 SE38Stage = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<int32> SE38Done;
    // English text from the original ESM record. The winning remaster record stores localization keys.
    UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FString> SE38Journal;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bSE38Complete = false;
    // Shipped SE38 item variables: 0 absent, 1 removed, 2 held by Una, 3 placed.
    UPROPERTY(EditAnywhere, BlueprintReadWrite) TMap<int32, int32> MuseumItems;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 MuseumContributions = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bMuseumTarget = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FString> SE38JournalKeys;
};

UCLASS()
class OBLIVIONPARITY_API UParitySaveGame : public USaveGame
{
    GENERATED_BODY()
public:
    UPROPERTY() int32 FormatVersion = 1;
    // UTC ticks provide stable ordering across process starts; zero falls back to the file timestamp for older saves.
    UPROPERTY() int64 SavedAtUtcTicks = 0;
    // Candidate-only menu preview schema; this is not the retail PlayerLevel/PlayerLocation/TES4 format.
    UPROPERTY() int32 PreviewSchemaVersion = 0;
    UPROPERTY() int32 PreviewLevel = 0;
    UPROPERTY() FString PreviewLocationKey;
    UPROPERTY() FString PreviewLocationLabel;
    UPROPERTY() FParitySnapshot Snapshot;
};

struct FParitySlotPreview
{
    int32 SchemaVersion = 0;
    int32 Level = 0;
    FString LocationKey;
    FString LocationLabel;
    bool bDerivedFromLegacySnapshot = false;
};

UCLASS()
class OBLIVIONPARITY_API UParityState : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    const FParitySnapshot& GetSnapshot() const { return State; }
    UFUNCTION(BlueprintPure) FParitySnapshot Snapshot() const { return State; }
    UFUNCTION(BlueprintCallable) void NewGame();
    static TArray<FParitySkill> ObservedNewGameSkillRanks();
    static TMap<FString, int32> ObservedNewGameAttributes();
    static FString SkillDisplayName(const FString& SkillKey);
    UFUNCTION(BlueprintCallable) bool SaveSlot(int32 Slot);
    UFUNCTION(BlueprintCallable) bool LoadSlot(int32 Slot);
    bool LoadSlotIf(int32 Slot,TFunctionRef<bool(const FParitySnapshot&)> Accept);
    void RestoreSnapshotAfterRejectedLoad(const FParitySnapshot& Snapshot);
    int32 NewestPlayableSlot(TFunctionRef<bool(const FParitySnapshot&)> Accept) const;
    bool ReadSlotPreview(int32 Slot,FParitySlotPreview& Out) const;
    FString SlotPreviewText(int32 Slot);
    static FString LocationDisplayLabel(const FString& PlayerCell);
    UFUNCTION(BlueprintPure) bool SlotExists(int32 Slot) const;
    UFUNCTION(BlueprintCallable) void SetPlayer(const FString& Cell, const FTransform& Transform);
    UFUNCTION(BlueprintCallable) bool AddItem(const FParityItem& Item);
    UFUNCTION(BlueprintCallable) bool RemoveItem(const FString& RefKey);
    UFUNCTION(BlueprintCallable) bool SetNPC(const FParityNPC& NPC);
    static bool IsValidPlacedNPCRecord(const FParityNPC& NPC);
    UFUNCTION(BlueprintCallable) void SetQuestStage(const FString& QuestKey, int32 Stage);
    UFUNCTION(BlueprintPure) int32 GetQuestStage(const FString& QuestKey) const;
    UFUNCTION(BlueprintCallable) void SetGameClock(int32 Weekday, int32 MinuteOfDay);
    bool AdvanceGameClock(float RealSeconds, float GameSecondsPerRealSecond);
    void MarkScheduleEvaluation();
    UFUNCTION(BlueprintCallable) bool SetProgression(int32 Level, const TMap<FString, int32>& Attributes);
    UFUNCTION(BlueprintCallable) bool RequestSE38Stage(int32 Stage);
    UFUNCTION(BlueprintPure) bool IsSE38StageDone(int32 Stage) const;
    UFUNCTION(BlueprintCallable) bool StartMuseumQuest();
    UFUNCTION(BlueprintCallable) bool DonateMuseumItem(int32 Number, const FString& RefKey);
    UFUNCTION(BlueprintCallable) bool PlaceMuseumItem(int32 Number);
    UFUNCTION(BlueprintCallable) bool NotifyUnaDeath();
    UFUNCTION(BlueprintPure) static FString MuseumItemBaseKey(int32 Number);
    static FString MuseumJournalText(int32 Stage);
    UFUNCTION(BlueprintCallable) bool SeedObservedPendingLevelScenario();
    UFUNCTION(BlueprintCallable) bool AddLevelingExperience(float Amount);
    UFUNCTION(BlueprintCallable) bool RefreshLevelUpPendingFromExperience();
    static float LevelExperienceThresholdForLevel(int32 Level);
    static bool IsValidProgressionState(const FParitySnapshot& Snapshot);
    static bool NormalizeProgressionState(FParitySnapshot& Snapshot);
    static bool AddLevelingExperienceToSnapshot(FParitySnapshot& Snapshot, float Amount);
    static bool NormalizeBookKnowledge(FParitySnapshot& Snapshot);
    bool RecordSkillBookRead(const FString& BookBaseKey, int32 SkillIndex, bool& bAwarded);
    FParityTrainingEvaluation EvaluateTrainingOffer(const FParityTrainingOffer& Offer) const;
    bool PurchaseTrainingOffer(const FParityTrainingOffer& Offer, FParityTrainingEvaluation& Evaluation);
    UFUNCTION(BlueprintCallable) bool BeginRestLevelUp();
    UFUNCTION(BlueprintCallable) bool AdjustLevelAttribute(const FString& Attribute, int32 Delta);
    UFUNCTION(BlueprintPure) int32 LevelUpPointsRemaining() const;
    UFUNCTION(BlueprintCallable) bool ConfirmRestLevelUp();
    UFUNCTION(BlueprintCallable) void CancelRestLevelUp();
private:
    friend void RunParitySkillsScenario(AParityPlayer& Player, const FString& Phase, const FString& ReportFile);
    friend void RunParityTrainingScenario(AParityPlayer& Player,const FString& Phase,const FString& ReportFile);
    friend void RunParityTrainingWorldScenario(AParityPlayer& Player,const FString& Phase,const FString& ReportFile);
    friend void RunParitySaveWriterScenario(AParityPlayer& Player,const FString& Phase,const FString& ReportFile);
    bool SaveSlotInternal(int32 Slot,const FString& StopBeforeCommitMarker,const FString& ReadyMarker,const FString& WaitForCommitFile);
    friend void RunParityBookScenario(AParityPlayer& Player,const FString& Phase,const FString& ReportFile);
    UPROPERTY() FParitySnapshot State;
    TMap<int32,FString> SlotPreviewTextCache;
    FString SaveWriterTestStopMarker;
    FString SaveWriterTestReadyMarker;
    FString SaveWriterTestWaitForCommitFile;
    FString LastSaveWriterStage;
    int32 LastSaveWriterError = 0;
    static FString SlotName(int32 Slot);
};
