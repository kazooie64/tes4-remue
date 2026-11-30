#include "ParityTraining.h"
#include "ParityState.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

namespace
{
    bool bAttemptedLoad = false;
    bool bTrainingDataValid = false;
    FString TrainingDataError;
    TSharedPtr<FJsonObject> TrainingDataRoot;

    bool EnsureTrainingData()
    {
        if (bAttemptedLoad) return bTrainingDataValid;
        bAttemptedLoad = true;
        const FString Path = FPaths::ProjectContentDir() / TEXT("ParityData/training-offers.json");
        FString Json;
        if (!FFileHelper::LoadFileToString(Json, *Path))
        {
            TrainingDataError = FString::Printf(TEXT("Could not read training data: %s"), *Path);
            return false;
        }
        const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
        if (!FJsonSerializer::Deserialize(Reader, TrainingDataRoot) || !TrainingDataRoot.IsValid())
        {
            TrainingDataError = TEXT("Training data is not valid JSON");
            return false;
        }
        double Schema=0., Build=0.;
        if (!TrainingDataRoot->TryGetNumberField(TEXT("schema"),Schema) || Schema!=1. ||
            !TrainingDataRoot->TryGetNumberField(TEXT("build"),Build) || Build!=19115871.)
        {
            TrainingDataError = TEXT("Training data schema/build does not match this candidate");
            return false;
        }
        bTrainingDataValid = true;
        return true;
    }

    bool ReadInt(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, int32& Out)
    {
        double Value=0.;
        if (!Object.IsValid() || !Object->TryGetNumberField(Key,Value) || !FMath::IsFinite(Value) ||
            Value!=FMath::FloorToDouble(Value) || Value<double(MIN_int32) || Value>double(MAX_int32)) return false;
        Out=int32(Value);
        return true;
    }

    bool ReadString(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, FString& Out)
    {
        return Object.IsValid() && Object->TryGetStringField(Key,Out) && !Out.IsEmpty();
    }

    bool ReadObject(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, TSharedPtr<FJsonObject>& Out)
    {
        const TSharedPtr<FJsonObject>* Field=nullptr;
        if (!Object.IsValid() || !Object->TryGetObjectField(Key,Field) || !Field || !Field->IsValid()) return false;
        Out=*Field;
        return true;
    }

    bool ParseRohssanOffer(FParityTrainingOffer& Out, FString& Error)
    {
        TSharedPtr<FJsonObject> Trainer, Offer, Capacity;
        if (!ReadObject(TrainingDataRoot,TEXT("trainer"),Trainer) ||
            !ReadObject(TrainingDataRoot,TEXT("offer"),Offer) ||
            !ReadObject(TrainingDataRoot,TEXT("lesson_capacity"),Capacity))
        {
            Error=TEXT("Training data must contain trainer, offer, and lesson capacity objects");
            return false;
        }
        int32 SkillEnum=-1;
        if (!ReadString(Trainer,TEXT("form_key"),Out.TrainerFormKey) ||
            !ReadString(Trainer,TEXT("placed_ref_key"),Out.TrainerRefKey) ||
            !ReadString(Trainer,TEXT("cell_key"),Out.TrainerCellKey) ||
            !ReadString(Trainer,TEXT("display_name"),Out.TrainerName) ||
            !ReadString(Trainer,TEXT("menu_location"),Out.MenuLocation) ||
            !ReadString(Trainer,TEXT("skill_key"),Out.SkillKey) ||
            !Trainer->TryGetBoolField(TEXT("service_enabled"),Out.bServiceEnabled) ||
            !ReadInt(Trainer,TEXT("taught_skill_enum"),SkillEnum) ||
            !ReadInt(Trainer,TEXT("maximum_training_rank"),Out.SkillCap) ||
            !ReadString(Offer,TEXT("id"),Out.Id) ||
            !ReadString(Offer,TEXT("price_model"),Out.PriceModel) ||
            !ReadString(Offer,TEXT("availability_model"),Out.AvailabilityLimit) ||
            !ReadInt(Capacity,TEXT("observed_maximum"),Out.LessonsPerLevelLimit))
        {
            Error=TEXT("Training data contains a missing or invalid source-backed trainer field");
            return false;
        }
        const TArray<TSharedPtr<FJsonValue>>* VisibleRows=nullptr;
        const TArray<TSharedPtr<FJsonValue>>* QuoteRows=nullptr;
        if (!Offer->TryGetArrayField(TEXT("observed_visible_ranks"),VisibleRows) || !VisibleRows ||
            !Offer->TryGetArrayField(TEXT("observed_quotes"),QuoteRows) || !QuoteRows || QuoteRows->IsEmpty())
        {
            Error=TEXT("Training offer is missing observed visible ranks or exact quotes");
            return false;
        }
        for (const TSharedPtr<FJsonValue>& Value:*VisibleRows)
        {
            if (!Value.IsValid() || Value->Type!=EJson::Number) { Error=TEXT("Invalid observed visible rank"); return false; }
            const double Number=Value->AsNumber();
            if (!FMath::IsFinite(Number) || Number!=FMath::FloorToDouble(Number) || Number<0. || Number>100.) { Error=TEXT("Observed visible rank is out of range"); return false; }
            const int32 Rank=int32(Number);
            if (Out.ObservedVisibleRanks.Contains(Rank)) { Error=TEXT("Duplicate observed visible rank"); return false; }
            Out.ObservedVisibleRanks.Add(Rank);
        }
        for (const TSharedPtr<FJsonValue>& Value:*QuoteRows)
        {
            TSharedPtr<FJsonObject> Row=Value.IsValid()?Value->AsObject():nullptr;
            FParityTrainingQuote Quote;
            if (!ReadInt(Row,TEXT("skill_rank"),Quote.SkillRank) || !ReadInt(Row,TEXT("cost"),Quote.Cost) ||
                !ReadString(Row,TEXT("evidence_path"),Quote.EvidencePath) ||
                !ReadString(Row,TEXT("evidence_sha256"),Quote.EvidenceSha256) || Quote.Cost<0 ||
                Quote.SkillRank<0 || Quote.SkillRank>Out.SkillCap)
            {
                Error=TEXT("Training quote row is invalid");
                return false;
            }
            if (Out.ObservedQuotes.ContainsByPredicate([&Quote](const FParityTrainingQuote& Existing){return Existing.SkillRank==Quote.SkillRank;}))
            {
                Error=TEXT("Duplicate exact training quote rank");
                return false;
            }
            Out.ObservedQuotes.Add(MoveTemp(Quote));
        }
        if (SkillEnum!=0) { Error=TEXT("Rohssan taught-skill enum is not the pinned Armorer value"); return false; }
        for (int32 Rank : Out.ObservedVisibleRanks)
        {
            const bool bHasQuote=Out.ObservedQuotes.ContainsByPredicate([Rank](const FParityTrainingQuote& Q){return Q.SkillRank==Rank;});
            if (!bHasQuote) { Error=TEXT("Visible training rank has no observed quote"); return false; }
        }
        return FParityTrainingData::ValidateRohssanArmorerOffer(Out,Error);
    }
}

bool FParityTrainingData::LoadRohssanArmorerOffer(FParityTrainingOffer& Out, FString& Error)
{
    Out=FParityTrainingOffer();
    if (!EnsureTrainingData()) { Error=TrainingDataError; return false; }
    return ParseRohssanOffer(Out,Error);
}

bool FParityTrainingData::LoadCase8Fixture(const TCHAR* Key, FParityTrainingFixture& Out, FString& Error)
{
    Out=FParityTrainingFixture();
    if (!EnsureTrainingData()) { Error=TrainingDataError; return false; }
    TSharedPtr<FJsonObject> Fixtures, Fixture;
    if (!ReadObject(TrainingDataRoot,TEXT("case8_fixture"),Fixtures) ||
        !ReadObject(Fixtures,Key,Fixture) || !ReadInt(Fixture,TEXT("player_level"),Out.PlayerLevel) ||
        !ReadInt(Fixture,TEXT("armorer_rank"),Out.ArmorerRank) || !ReadInt(Fixture,TEXT("gold"),Out.Gold) ||
        !ReadInt(Fixture,TEXT("lessons_used_this_level"),Out.LessonsUsedThisLevel) ||
        !ReadString(Fixture,TEXT("source_save"),Out.SourceSave) ||
        !ReadString(Fixture,TEXT("source_save_sha256"),Out.SourceSaveSha256))
    {
        Error=FString::Printf(TEXT("Case 8 fixture '%s' is incomplete"),Key);
        return false;
    }
    TSharedPtr<FJsonObject> Attributes;
    if (!ReadObject(Fixture,TEXT("attributes"),Attributes))
    {
        Error=TEXT("Case 8 fixture is missing its typed attribute baseline");
        return false;
    }
    static const TCHAR* AttributeNames[]={TEXT("Strength"),TEXT("Intelligence"),TEXT("Willpower"),TEXT("Agility"),
        TEXT("Speed"),TEXT("Endurance"),TEXT("Personality"),TEXT("Luck")};
    static const int32 AttributeValues[]={55,40,40,30,30,55,50,50};
    bool bAttributesMatchSource=Attributes->Values.Num()==UE_ARRAY_COUNT(AttributeNames);
    for (int32 I=0;I<UE_ARRAY_COUNT(AttributeNames);++I)
    {
        int32 Value=0;
        if (!ReadInt(Attributes,AttributeNames[I],Value)) { bAttributesMatchSource=false; continue; }
        Out.Attributes.Add(AttributeNames[I],Value);
        if (Value!=AttributeValues[I]) bAttributesMatchSource=false;
    }
    if (!bAttributesMatchSource)
    {
        Error=TEXT("Case 8 fixture attributes do not match the pinned Ragnarock stock save");
        return false;
    }
    double XP=0.;
    if (!Fixture->TryGetNumberField(TEXT("leveling_experience_pool"),XP) || !FMath::IsFinite(XP) || XP<0. || XP>double(MAX_flt))
    {
        Error=TEXT("Case 8 leveling experience is missing or invalid");
        return false;
    }
    Out.LevelingExperiencePool=float(XP);
    double NextQuote=0.;
    if (Fixture->TryGetNumberField(TEXT("next_observed_quote"),NextQuote))
    {
        if (!FMath::IsFinite(NextQuote) || NextQuote!=FMath::FloorToDouble(NextQuote) || NextQuote<0. || NextQuote>double(MAX_int32))
        { Error=TEXT("Case 8 next quote is invalid"); return false; }
        Out.NextObservedQuote=int32(NextQuote);
    }
    if (Out.PlayerLevel<1 || Out.ArmorerRank<0 || Out.ArmorerRank>100 || Out.Gold<0 ||
        Out.LessonsUsedThisLevel<0 || Out.LessonsUsedThisLevel>5)
    {
        Error=TEXT("Case 8 fixture values are out of range");
        return false;
    }
    const FString FixtureKey(Key);
    const bool bMatchesPinnedPre=FixtureKey==TEXT("baseline") && Out.PlayerLevel==1 && Out.ArmorerRank==30 &&
        Out.Gold==303 && Out.LessonsUsedThisLevel==0 && Out.NextObservedQuote==0 &&
        Out.LevelingExperiencePool==4937.4248046875f &&
        Out.SourceSave==TEXT("Sol8PreLesson29") &&
        Out.SourceSaveSha256==TEXT("306b2b044076eede4b0395b630350f9b62c0bc41461f50262564a3264a27ef66");
    const bool bMatchesPinnedPost=(FixtureKey==TEXT("after_purchase") || FixtureKey==TEXT("after_fresh_process_reload")) &&
        Out.PlayerLevel==1 && Out.ArmorerRank==31 && Out.Gold==3 && Out.LessonsUsedThisLevel==1 &&
        Out.NextObservedQuote==310 && Out.LevelingExperiencePool==5101.74169921875f &&
        ((FixtureKey==TEXT("after_purchase") && Out.SourceSave==TEXT("Sol8PostLesson29") &&
            Out.SourceSaveSha256==TEXT("1d92fc0757b3dea702ccfd8616ea282f2113cd96b70ea343d4d32ba45c6eeff8")) ||
         (FixtureKey==TEXT("after_fresh_process_reload") && Out.SourceSave==TEXT("Sol8ReloadLesson29") &&
            Out.SourceSaveSha256==TEXT("de9fdddff35366c5a5b5ff06fd63b6016541b23bb349c4eaec9af7b77252769b")));
    if (!bMatchesPinnedPre && !bMatchesPinnedPost)
    {
        Error=TEXT("Case 8 fixture does not match the pinned stock saves");
        return false;
    }
    return true;
}

bool FParityTrainingData::ValidateRohssanArmorerOffer(const FParityTrainingOffer& Offer,FString& Error)
{
    Error.Empty();
    if (Offer.Id!=TEXT("rohssan-armorer-case8-observed") || Offer.TrainerFormKey!=TEXT("Oblivion.esm:01C14C") ||
        Offer.TrainerRefKey!=TEXT("Oblivion.esm:01D15A") || Offer.TrainerCellKey!=TEXT("Oblivion.esm:02C170") ||
        Offer.TrainerName!=TEXT("Rohssan") || Offer.MenuLocation!=TEXT("A Fighting Chance") ||
        Offer.SkillKey!=TEXT("armorer") || !Offer.bServiceEnabled || Offer.SkillCap!=70 ||
        Offer.LessonsPerLevelLimit!=5 ||
        Offer.AvailabilityLimit!=TEXT("The UI exposed the offer at ranks 30 and 31. The upstream TrainAvailable producer is unresolved; no formula is inferred.") ||
        Offer.PriceModel!=TEXT("none; all other ranks have no quote and fail closed"))
    {
        Error=TEXT("Rohssan offer identity, service, cap, location, or capacity is invalid");
        return false;
    }
    if (Offer.ObservedVisibleRanks.Num()!=2 || !Offer.ObservedVisibleRanks.Contains(30) || !Offer.ObservedVisibleRanks.Contains(31) ||
        Offer.ObservedQuotes.Num()!=2)
    {
        Error=TEXT("Only the two observed Rohssan rank rows are supported");
        return false;
    }
    const FParityTrainingQuote* Rank30=Offer.ObservedQuotes.FindByPredicate([](const FParityTrainingQuote& Q){return Q.SkillRank==30;});
    const FParityTrainingQuote* Rank31=Offer.ObservedQuotes.FindByPredicate([](const FParityTrainingQuote& Q){return Q.SkillRank==31;});
    if (!Rank30 || !Rank31 || Rank30->Cost!=300 || Rank31->Cost!=310 ||
        Rank30->EvidencePath!=TEXT("scenarios/gameplay-rules/factory-20261127/review/sol-native/case8-natural-20261129/20261129002207_1.jpg") ||
        Rank30->EvidenceSha256!=TEXT("02301b29aa637bce9d5928ddc721b9295b35adeda0f4155a355e5f0e28ca05f6") ||
        Rank31->EvidencePath!=TEXT("scenarios/gameplay-rules/factory-20261127/review/sol-native/case8-natural-20261129/20261129002215_1.jpg") ||
        Rank31->EvidenceSha256!=TEXT("99c0907a9c6c9aa1738ba1747e812d8f4c4355b95856800c3dc578eda2695a38"))
    {
        Error=TEXT("Training quote data does not match the two pinned stock screenshots");
        return false;
    }
    return true;
}

bool FParityTrainingData::CanOpenRohssanOfferFromTalkTarget(const FParityTrainingOffer& Offer,const FString& CurrentCell,
    const FString& TargetAction,const FString& TargetRef,const FString& TargetBase,FString& Error)
{
    if (!ValidateRohssanArmorerOffer(Offer,Error)) return false;
    FString Cell=CurrentCell;
    if (Cell.StartsWith(TEXT("Atlas:"))) Cell=Cell.Mid(6);
    if (Cell!=Offer.TrainerCellKey)
    {
        Error=TEXT("Rohssan's service is only available in A Fighting Chance");
        return false;
    }
    if (TargetAction!=TEXT("Talk") || TargetRef!=Offer.TrainerRefKey || TargetBase!=Offer.TrainerFormKey)
    {
        Error=TEXT("The aimed Talk target is not Rohssan");
        return false;
    }
    return true;
}

FParityTrainingEvaluation UParityState::EvaluateTrainingOffer(const FParityTrainingOffer& Offer) const
{
    FParityTrainingEvaluation Result;
    FString OfferError;
    if (!FParityTrainingData::ValidateRohssanArmorerOffer(Offer,OfferError))
    {
        Result.Reason=OfferError;
        return Result;
    }
    Result.SkillCap=Offer.SkillCap;
    Result.Gold=State.PlayerGold;
    Result.LessonsUsed=State.TrainingLessonsUsedThisLevel;
    Result.LessonsLimit=Offer.LessonsPerLevelLimit;
    if (State.TrainingStateSchemaVersion!=1 || State.TrainingLevel!=State.Level || State.PlayerGold<0 ||
        State.TrainingLessonsUsedThisLevel<0 || State.TrainingLessonsUsedThisLevel>Offer.LessonsPerLevelLimit)
    {
        Result.Reason=TEXT("Training state is invalid");
        return Result;
    }
    const FParitySkill* Skill=State.Skills.FindByPredicate([&Offer](const FParitySkill& S){return S.SkillKey==Offer.SkillKey;});
    if (!Skill || Skill->Rank<0 || Skill->Rank>100)
    {
        Result.Reason=TEXT("Required skill state is unavailable");
        return Result;
    }
    Result.SkillRank=Skill->Rank;
    Result.bOfferVisible=Offer.bServiceEnabled && Offer.ObservedVisibleRanks.Contains(Skill->Rank);
    const FParityTrainingQuote* Quote=Offer.ObservedQuotes.FindByPredicate([Skill](const FParityTrainingQuote& Q){return Q.SkillRank==Skill->Rank;});
    if (Quote && Quote->Cost>=0)
    {
        Result.bQuoteKnown=true;
        Result.Cost=Quote->Cost;
        // The observed widget uses a strict greater-than gold comparison.
        Result.bEnoughGold=State.PlayerGold>Quote->Cost;
    }
    if (!Offer.bServiceEnabled) Result.Reason=TEXT("Trainer service is unavailable");
    else if (Skill->Rank>=Offer.SkillCap) Result.Reason=TEXT("Training skill cap reached");
    else if (!Result.bQuoteKnown) Result.Reason=TEXT("No observed price for this rank");
    else if (State.TrainingLessonsUsedThisLevel>=Offer.LessonsPerLevelLimit) Result.Reason=TEXT("Training limit reached for this level");
    else if (!Result.bEnoughGold) Result.Reason=TEXT("Gold must be greater than the quoted cost");
    else if (!Result.bOfferVisible) Result.Reason=TEXT("This offer is not visible at the current rank");
    else
    {
        Result.bTrainEnabled=true;
        Result.Reason=TEXT("Ready to train");
    }
    return Result;
}

bool UParityState::PurchaseTrainingOffer(const FParityTrainingOffer& Offer, FParityTrainingEvaluation& Evaluation)
{
    Evaluation=EvaluateTrainingOffer(Offer);
    if (!Evaluation.bTrainEnabled) return false;
    FParitySnapshot Candidate=State;
    FParitySkill* Skill=Candidate.Skills.FindByPredicate([&Offer](const FParitySkill& S){return S.SkillKey==Offer.SkillKey;});
    if (!Skill || Skill->Rank!=Evaluation.SkillRank || Evaluation.Cost<0 || Candidate.PlayerGold<=Evaluation.Cost ||
        Candidate.TrainingLessonsUsedThisLevel>=Evaluation.LessonsLimit || Skill->Rank>=Evaluation.SkillCap)
    {
        Evaluation.bTrainEnabled=false;
        Evaluation.Reason=TEXT("Training state changed before purchase");
        return false;
    }
    if (!UParityState::IsValidProgressionState(Candidate))
    {
        Evaluation.bTrainEnabled=false;
        Evaluation.Reason=TEXT("Progression XP state is invalid");
        return false;
    }
    const int32 RankBeforeLesson=Skill->Rank;
    Candidate.PlayerGold-=Evaluation.Cost;
    ++Skill->Rank;
    ++Candidate.TrainingLessonsUsedThisLevel;
    const float Award=FMath::Pow(float(RankBeforeLesson),1.5f);
    if (!UParityState::AddLevelingExperienceToSnapshot(Candidate,Award))
    {
        Evaluation.bTrainEnabled=false;
        Evaluation.Reason=TEXT("Training XP award failed progression validation");
        return false;
    }
    if (Candidate.TrainingStateSchemaVersion!=1 || Candidate.TrainingLevel!=Candidate.Level || Candidate.PlayerGold<0)
    {
        Evaluation.bTrainEnabled=false;
        Evaluation.Reason=TEXT("Training transaction failed validation");
        return false;
    }
    State=MoveTemp(Candidate);
    return true;
}
