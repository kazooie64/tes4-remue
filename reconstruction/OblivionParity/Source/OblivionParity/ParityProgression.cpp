#include "ParityState.h"

// Build 19115871 cooked DT_LevelUpAttributesParameters, ordinal 104805 export 0;
// LevelUpMenu CDO ordinal 251445: MaxPointsNb=12, MaxModifiedAttributes=3.
// These are source values; a controlled retail before/after comparison is pending.
static const TCHAR* AttributeNames[] = { TEXT("Strength"), TEXT("Intelligence"), TEXT("Willpower"),
    TEXT("Agility"), TEXT("Speed"), TEXT("Endurance"), TEXT("Personality"), TEXT("Luck") };

static bool ValidAttribute(const FString& Name)
{
    for (const TCHAR* N : AttributeNames) if (Name == N) return true;
    return false;
}

float UParityState::LevelExperienceThresholdForLevel(int32 Level)
{
    if (Level < 1) return 0.f;
    // Runtime CDO values read from build 19115871: base 1940, factor 60, exponent 1.75.
    return 1940.f + 60.f * FMath::Pow(float(Level), 1.75f);
}

bool UParityState::IsValidProgressionState(const FParitySnapshot& Snapshot)
{
    if (Snapshot.Level < 1 || Snapshot.LegacyPendingLevelAwards < 0 ||
        !FMath::IsFinite(Snapshot.LevelingExperiencePool) || Snapshot.LevelingExperiencePool < 0.f) return false;
    if (Snapshot.ProgressionStateSchemaVersion == 0)
        return Snapshot.LevelingExperiencePool == 0.f && Snapshot.LegacyPendingLevelAwards == 0;
    if (Snapshot.ProgressionStateSchemaVersion != 1) return false;
    const bool bExpectedPending = Snapshot.LegacyPendingLevelAwards > 0 ||
        Snapshot.LevelingExperiencePool >= LevelExperienceThresholdForLevel(Snapshot.Level);
    return Snapshot.bLevelUpPending == bExpectedPending && (!Snapshot.bRestLevelUpOpen || bExpectedPending);
}

bool UParityState::NormalizeProgressionState(FParitySnapshot& Snapshot)
{
    // Old candidate slots used only a bool. Preserve it until an actual numeric XP
    // award is added, then convert it into one banked level award.
    if (Snapshot.ProgressionStateSchemaVersion == 0)
        return Snapshot.LevelingExperiencePool == 0.f && Snapshot.LegacyPendingLevelAwards == 0;
    return IsValidProgressionState(Snapshot);
}

bool UParityState::RefreshLevelUpPendingFromExperience()
{
    if (State.ProgressionStateSchemaVersion == 0) return IsValidProgressionState(State);
    if (State.ProgressionStateSchemaVersion != 1 || !FMath::IsFinite(State.LevelingExperiencePool) ||
        State.LevelingExperiencePool < 0.f || State.Level < 1 || State.LegacyPendingLevelAwards < 0) return false;
    State.bLevelUpPending = State.LegacyPendingLevelAwards > 0 ||
        State.LevelingExperiencePool >= LevelExperienceThresholdForLevel(State.Level);
    return IsValidProgressionState(State);
}

bool UParityState::AddLevelingExperienceToSnapshot(FParitySnapshot& Snapshot, float Amount)
{
    if (!FMath::IsFinite(Amount) || Amount < 0.f || !IsValidProgressionState(Snapshot)) return false;
    FParitySnapshot Candidate = Snapshot;
    if (Candidate.ProgressionStateSchemaVersion == 0)
    {
        Candidate.LegacyPendingLevelAwards = Candidate.bLevelUpPending ? 1 : 0;
        Candidate.ProgressionStateSchemaVersion = 1;
    }
    Candidate.LevelingExperiencePool += Amount;
    if (!FMath::IsFinite(Candidate.LevelingExperiencePool)) return false;
    Candidate.bLevelUpPending = Candidate.LegacyPendingLevelAwards > 0 ||
        Candidate.LevelingExperiencePool >= LevelExperienceThresholdForLevel(Candidate.Level);
    if (!IsValidProgressionState(Candidate)) return false;
    Snapshot = MoveTemp(Candidate);
    return true;
}

bool UParityState::AddLevelingExperience(float Amount)
{
    return AddLevelingExperienceToSnapshot(State, Amount);
}

bool UParityState::SeedObservedPendingLevelScenario()
{
    // Exact pinned post-lesson XP produces the observed level-1 eligibility state.
    static const int32 Values[] = { 55, 40, 40, 30, 30, 55, 50, 50 };
    if (State.Level!=1) { State.TrainingLessonsUsedThisLevel=0; State.TrainingLevel=1; }
    State.Level = 1; State.Attributes.Empty();
    for (int32 I=0; I<8; ++I) State.Attributes.Add(AttributeNames[I], Values[I]);
    State.TrainingStateSchemaVersion=1; State.PlayerGold=3; State.TrainingLevel=1; State.TrainingLessonsUsedThisLevel=1;
    for (FParitySkill& Skill:State.Skills) if (Skill.SkillKey==TEXT("armorer")) Skill.Rank=31;
    State.ProgressionStateSchemaVersion=1;
    State.LevelingExperiencePool=5101.74169921875f;
    State.LegacyPendingLevelAwards=0;
    State.bRestLevelUpOpen = false; State.LevelUpAllocations.Empty();
    return RefreshLevelUpPendingFromExperience() && State.bLevelUpPending;
}

bool UParityState::BeginRestLevelUp()
{
    if (!RefreshLevelUpPendingFromExperience()) return false;
    if (!State.bLevelUpPending || State.bRestLevelUpOpen) return false;
    for (const TCHAR* Name : AttributeNames) if (!State.Attributes.Contains(Name)) return false;
    State.LevelUpAllocations.Empty(); State.bRestLevelUpOpen = true; return true;
}

int32 UParityState::LevelUpPointsRemaining() const
{
    int32 Used=0;
    for (const auto& Pair : State.LevelUpAllocations) Used += Pair.Value * (Pair.Key == TEXT("Luck") ? 4 : 1);
    return 12 - Used;
}

bool UParityState::AdjustLevelAttribute(const FString& Attribute, int32 Delta)
{
    if (!State.bRestLevelUpOpen || !ValidAttribute(Attribute) || (Delta != 1 && Delta != -1)) return false;
    const int32 Current = State.LevelUpAllocations.FindRef(Attribute);
    if (Delta < 0)
    {
        if (Current == 0) return false;
        if (Current == 1) State.LevelUpAllocations.Remove(Attribute);
        else State.LevelUpAllocations.Add(Attribute, Current - 1);
        return true;
    }
    const int32 Cost = Attribute == TEXT("Luck") ? 4 : 1;
    const int32 Maximum = Attribute == TEXT("Luck") ? 1 : 5;
    if ((Current == 0 && State.LevelUpAllocations.Num() >= 3) || Current >= Maximum ||
        State.Attributes.FindRef(Attribute) + Current >= 100 || LevelUpPointsRemaining() < Cost) return false;
    State.LevelUpAllocations.Add(Attribute, Current + 1); return true;
}

bool UParityState::ConfirmRestLevelUp()
{
    if (!State.bRestLevelUpOpen || !State.bLevelUpPending || State.LevelUpAllocations.IsEmpty()) return false;
    // The menu enables confirmation when no further plus button is available.
    for (const TCHAR* Name : AttributeNames)
    {
        const FString Key(Name); const int32 Current = State.LevelUpAllocations.FindRef(Key);
        const int32 Cost = Key == TEXT("Luck") ? 4 : 1;
        const int32 Maximum = Key == TEXT("Luck") ? 1 : 5;
        if ((Current > 0 || State.LevelUpAllocations.Num() < 3) && Current < Maximum &&
            State.Attributes.FindRef(Key) + Current < 100 && LevelUpPointsRemaining() >= Cost) return false;
    }
    int32 LegacyAwardsAfter=State.LegacyPendingLevelAwards;
    float ExperienceAfter=State.LevelingExperiencePool;
    if (State.ProgressionStateSchemaVersion == 1)
    {
        if (LegacyAwardsAfter > 0) --LegacyAwardsAfter;
        else
        {
            const float Threshold=LevelExperienceThresholdForLevel(State.Level);
            if (ExperienceAfter < Threshold) return false;
            ExperienceAfter=FMath::Max(0.f,ExperienceAfter-Threshold);
        }
    }
    for (const auto& Pair : State.LevelUpAllocations) State.Attributes.FindOrAdd(Pair.Key) += Pair.Value;
    if (State.ProgressionStateSchemaVersion == 1)
    {
        State.LegacyPendingLevelAwards=LegacyAwardsAfter;
        State.LevelingExperiencePool=ExperienceAfter;
    }
    ++State.Level;
    State.TrainingLessonsUsedThisLevel=0;
    State.TrainingLevel=State.Level;
    State.TrainingStateSchemaVersion=1;
    if (State.ProgressionStateSchemaVersion == 1)
        State.bLevelUpPending = State.LegacyPendingLevelAwards > 0 ||
            State.LevelingExperiencePool >= LevelExperienceThresholdForLevel(State.Level);
    else State.bLevelUpPending = false;
    State.bRestLevelUpOpen = false;
    State.LevelUpAllocations.Empty(); return true;
}

void UParityState::CancelRestLevelUp()
{
    State.bRestLevelUpOpen = false; State.LevelUpAllocations.Empty();
}
