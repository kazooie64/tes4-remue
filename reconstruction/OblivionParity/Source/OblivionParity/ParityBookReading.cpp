#include "ParityState.h"

namespace
{
    bool IsCanonicalBookBaseKey(const FString& Key)
    {
        static const FString Prefix=TEXT("Oblivion.esm:");
        if (Key.Len()!=Prefix.Len()+6 || !Key.StartsWith(Prefix)) return false;
        for (int32 I=Prefix.Len(); I<Key.Len(); ++I)
            if (!FChar::IsHexDigit(Key[I])) return false;
        return true;
    }
}

bool UParityState::NormalizeBookKnowledge(FParitySnapshot& Snapshot)
{
    if (Snapshot.BookKnowledgeSchemaVersion==0 && Snapshot.ReadSkillBookBaseKeys.IsEmpty())
        Snapshot.BookKnowledgeSchemaVersion=1;
    if (Snapshot.BookKnowledgeSchemaVersion!=1) return false;

    TSet<FString> Unique;
    for (const FString& Key:Snapshot.ReadSkillBookBaseKeys)
    {
        if (!IsCanonicalBookBaseKey(Key) || Unique.Contains(Key)) return false;
        Unique.Add(Key);
    }
    return true;
}

bool UParityState::RecordSkillBookRead(const FString& BookBaseKey, int32 SkillIndex, bool& bAwarded)
{
    bAwarded=false;
    if (!IsCanonicalBookBaseKey(BookBaseKey) || SkillIndex<0 || SkillIndex>=21) return false;

    FParitySnapshot Candidate=State;
    if (!NormalizeBookKnowledge(Candidate) || Candidate.SkillSchemaVersion!=1 ||
        Candidate.Skills.Num()!=21 || !IsValidProgressionState(Candidate)) return false;

    if (Candidate.ReadSkillBookBaseKeys.Contains(BookBaseKey))
    {
        State=MoveTemp(Candidate);
        return true;
    }

    FParitySkill& Skill=Candidate.Skills[SkillIndex];
    if (Skill.Rank<1 || Skill.Rank>=100) return false;
    const float Award=FMath::Pow(float(Skill.Rank),1.5f);
    if (!FMath::IsFinite(Award) || Award<=0.f) return false;

    ++Skill.Rank;
    if (!AddLevelingExperienceToSnapshot(Candidate,Award)) return false;
    Candidate.BookKnowledgeSchemaVersion=1;
    Candidate.ReadSkillBookBaseKeys.Add(BookBaseKey);
    if (!NormalizeBookKnowledge(Candidate)) return false;
    State=MoveTemp(Candidate);
    bAwarded=true;
    return true;
}
