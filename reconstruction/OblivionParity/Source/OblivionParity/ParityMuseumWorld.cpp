#include "ParityWorld.h"
#include "ParityState.h"
#include "Engine/GameInstance.h"

FTransform AParityWorld::BuildMuseumInspection()
{
    // Synthetic inspection room and proxies; base form keys are archived identities,
    // synthetic reference keys do not claim to be the original world placements.
    AddBox(FVector(100, 0, -20), FVector(1800, 1500, 40));
    AddBox(FVector(-800, 0, 150), FVector(30, 1500, 300));
    AddBox(FVector(1000, 0, 150), FVector(30, 1500, 300));
    AddBox(FVector(100, -750, 150), FVector(1800, 30, 300));
    AddBox(FVector(100, 750, 150), FVector(1800, 30, 300));
    const UParityState* S = GetGameInstance() ? GetGameInstance()->GetSubsystem<UParityState>() : nullptr;
    if (!S) return FTransform(FRotator::ZeroRotator, FVector(-500, 0, 96));

    FParityTarget Fixture; Fixture.RefKey=TEXT("MuseumInspection:PendingFixture");
    Fixture.DisplayName=TEXT("Observed pending-level fixture (replaces level and attributes)");
    Fixture.PromptAction=TEXT("Load inspection state"); Fixture.Action=TEXT("ProgressionSeed");
    Fixture.Location=FVector(-400, 260, 100); Fixture.Radius=40; AddTarget(Fixture,FVector(50,50,80));
    FParityTarget Bed; Bed.RefKey=TEXT("MuseumInspection:RestBed"); Bed.DisplayName=TEXT("Inspection bed");
    Bed.PromptAction=TEXT("Rest"); Bed.Action=TEXT("RestBed"); Bed.Location=FVector(-400,-260,80);
    Bed.Radius=65; AddTarget(Bed,FVector(150,80,35));

    const bool bUnaDead = S->GetSnapshot().NPCs.ContainsByPredicate([](const FParityNPC& N) {
        return N.RefKey.Equals(TEXT("Oblivion.esm:01586E"), ESearchCase::IgnoreCase) && N.bDead;
    });
    FParityTarget Una;
    Una.RefKey = TEXT("Oblivion.esm:01586E"); Una.BaseKey = TEXT("Oblivion.esm:01559E");
    Una.DisplayName = TEXT("Una Armina - museum inspection"); Una.Action = TEXT("MuseumTalk");
    Una.PromptAction = S->GetSnapshot().SE38Stage == 0 ? TEXT("Start museum quest") : TEXT("Donate and place one carried oddity");
    Una.Location = FVector(-150, 0, 100); Una.Radius = 65;
    if (!bUnaDead)
    {
        AddTarget(Una, FVector(55, 40, 170));
        FParityTarget Death;
        Death.RefKey = TEXT("MuseumInspection:DeathControl"); Death.DisplayName = TEXT("Una death event (inspection control)");
        Death.Action = TEXT("MuseumDeath"); Death.PromptAction = TEXT("Simulate");
        Death.Location = FVector(-150, 250, 100); Death.Radius = 35; AddTarget(Death, FVector(45, 45, 80));
    }

    for (int32 Number = 1; Number <= 12; ++Number)
    {
        FParityTarget T; T.RefKey = FString::Printf(TEXT("MuseumInspection:Oddity%02d"), Number);
        T.BaseKey = UParityState::MuseumItemBaseKey(Number);
        T.DisplayName = FString::Printf(TEXT("Oddity %d [%s]"), Number, *T.BaseKey);
        T.Action = TEXT("Take"); T.PromptAction = TEXT("Take");
        T.Location = FVector(100 + ((Number - 1) / 4) * 240, -450 + ((Number - 1) % 4) * 300, 100);
        T.Radius = 30;
        if (!S->GetSnapshot().CollectedRefs.Contains(T.RefKey)) AddTarget(T, FVector(35, 35, 35));
    }
    return FTransform(FRotator::ZeroRotator, FVector(-500, 0, 96));
}

bool AParityWorld::ActivateMuseumTarget(const FParityTarget& Target)
{
    UParityState* S = GetGameInstance() ? GetGameInstance()->GetSubsystem<UParityState>() : nullptr;
    if (!S) return false;
    if (Target.Action == TEXT("MuseumDeath"))
    {
        FParityNPC Una; Una.RefKey = TEXT("Oblivion.esm:01586E"); Una.Cell = TEXT("MuseumInspection");
        Una.Transform = FTransform(FRotator::ZeroRotator, FVector(-150, 0, 100)); Una.Health = 0; Una.bDead = true;
        if (!S->SetNPC(Una) || !S->NotifyUnaDeath()) return false;
        LoadCell(CurrentCellKey);
        return true;
    }
    if (Target.Action != TEXT("MuseumTalk")) return false;
    if (S->GetSnapshot().SE38Stage == 0) { if (!S->StartMuseumQuest()) return false; }
    else
    {
        int32 Found = 0; FString Ref;
        for (int32 Number = 1; Number <= 12 && !Found; ++Number)
            for (const FParityItem& Item : S->GetSnapshot().Inventory)
                if (Item.BaseKey.Equals(UParityState::MuseumItemBaseKey(Number), ESearchCase::IgnoreCase))
                { Found = Number; Ref = Item.RefKey; break; }
        if (!Found || !S->DonateMuseumItem(Found, Ref)) return false;
        // Explicit inspection-scene shortcut for Una's later placement package.
        if (!S->PlaceMuseumItem(Found)) return false;
    }
    LoadCell(CurrentCellKey);
    return true;
}
