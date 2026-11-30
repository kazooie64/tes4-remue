#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "ParityState.h"

struct FAloysModelInput
{
    int32 MinuteOfDay = 12 * 60;
    int32 Weekday = 0;
    TMap<FString, int32> QuestStages;
    bool bSameCell = false;
    FString ActorCellKey;
    FString SameCellReferenceCellKey;
    double DistanceArgumentTES = 0.0;
    int32 FirstLinkOrdinal = MIN_int32;
    int32 LastLinkOrdinal = MAX_int32;
    TSet<FString> IncludedForms;
    bool bRequireRecordedRandomDraws = false;
    TArray<int32> RecordedRandomDraws;
    int32 CandidateRandomSeed = 1;
};

struct FAloysPackageDecision
{
    FString Form;
    FString Plugin;
    FString Kind;
    int32 LinkOrdinal = -1;
    bool bScheduleActive = false;
    bool bConditionsPass = false;
    bool bEligible = false;
    TArray<TSharedPtr<FJsonValue>> ConditionResults;
};

struct FAloysModelResult
{
    bool bValid = false;
    FString Error;
    FString SelectedForm;
    FString SelectedPlugin;
    FString SelectedKind;
    int32 EvaluatedCount = 0;
    int32 RandomDrawsConsumed = 0;
    TArray<FAloysPackageDecision> Decisions;
};

// Data-driven evaluator over the ordered package-link rows exported from the
// winning NPC_ record. It does not implement retail AI movement or RNG.
class FAloysPackageModel
{
public:
    static bool Load(const FString& Path, TSharedPtr<FJsonObject>& OutRoot, FString& OutError);
    static bool ValidateSource(const TSharedPtr<FJsonObject>& Root, FString& OutError);
    static TArray<bool> ScheduleActivity(const TSharedPtr<FJsonObject>& Root, int32 MinuteOfDay, int32 Weekday);
    static FAloysModelResult Evaluate(const TSharedPtr<FJsonObject>& Root,
                                     const FAloysModelInput& Input);
};
