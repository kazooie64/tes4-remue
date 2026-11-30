#pragma once

#include "CoreMinimal.h"

class AParityPlayer;
void RunParityTrainingWorldScenario(AParityPlayer& Player,const FString& Phase,const FString& ReportFile);

struct FParityTrainingQuote
{
    int32 SkillRank = -1;
    int32 Cost = -1;
    FString EvidencePath;
    FString EvidenceSha256;
};

// Only explicit, source-pinned quote points are allowed. There is no price curve.
struct FParityTrainingOffer
{
    FString Id;
    FString TrainerFormKey;
    FString TrainerRefKey;
    FString TrainerCellKey;
    FString TrainerName;
    FString MenuLocation;
    FString SkillKey;
    bool bServiceEnabled = false;
    int32 SkillCap = 0;
    int32 LessonsPerLevelLimit = 0;
    TArray<int32> ObservedVisibleRanks;
    TArray<FParityTrainingQuote> ObservedQuotes;
    FString AvailabilityLimit;
    FString PriceModel;
};

struct FParityTrainingFixture
{
    int32 PlayerLevel = 1;
    TMap<FString,int32> Attributes;
    int32 ArmorerRank = 0;
    int32 Gold = 0;
    int32 LessonsUsedThisLevel = 0;
    float LevelingExperiencePool = 0.f;
    int32 NextObservedQuote = 0;
    FString SourceSave;
    FString SourceSaveSha256;
};

struct FParityTrainingEvaluation
{
    bool bQuoteKnown = false;
    bool bOfferVisible = false;
    bool bEnoughGold = false;
    bool bTrainEnabled = false;
    int32 SkillRank = 0;
    int32 SkillCap = 0;
    int32 Cost = 0;
    int32 Gold = 0;
    int32 LessonsUsed = 0;
    int32 LessonsLimit = 0;
    FString Reason;
};

class FParityTrainingData
{
public:
    static bool LoadRohssanArmorerOffer(FParityTrainingOffer& Out, FString& Error);
    static bool LoadCase8Fixture(const TCHAR* Key, FParityTrainingFixture& Out, FString& Error);
    static bool ValidateRohssanArmorerOffer(const FParityTrainingOffer& Offer,FString& Error);
    static bool CanOpenRohssanOfferFromTalkTarget(const FParityTrainingOffer& Offer,const FString& CurrentCell,
        const FString& TargetAction,const FString& TargetRef,const FString& TargetBase,FString& Error);
};
