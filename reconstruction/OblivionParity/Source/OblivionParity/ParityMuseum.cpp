#include "ParityState.h"

// Build 19115871: the winning SE38 quest is in AltarESPMain.esp; the winning
// SE38SCRIPT, SE38OdditySCRIPT, SEUnaArminaSCRIPT and donation INFO are in Oblivion.esm.
FString UParityState::MuseumItemBaseKey(int32 Number)
{
    static const TCHAR* Keys[] = {
        TEXT("Oblivion.esm:04340E"), TEXT("Oblivion.esm:043410"),
        TEXT("Oblivion.esm:078977"), TEXT("Oblivion.esm:06D0F3"),
        TEXT("Oblivion.esm:081E61"), TEXT("Oblivion.esm:081E5E"),
        TEXT("Oblivion.esm:081E60"), TEXT("Oblivion.esm:081E6E"),
        TEXT("Oblivion.esm:081E63"), TEXT("Oblivion.esm:081E65"),
        TEXT("Oblivion.esm:081E68"), TEXT("Oblivion.esm:081E9A")
    };
    return Number >= 1 && Number <= 12 ? FString(Keys[Number - 1]) : FString();
}

bool UParityState::StartMuseumQuest()
{
    if (State.SE38Stage != 0) return false;
    RequestSE38Stage(5);
    return RequestSE38Stage(10);
}

bool UParityState::DonateMuseumItem(int32 Number, const FString& RefKey)
{
    if (Number < 1 || Number > 12 || State.SE38Stage <= 0 || State.bSE38Complete ||
        State.MuseumItems.FindRef(Number) >= 2) return false;
    const FString Key = MuseumItemBaseKey(Number);
    const int32 Index = State.Inventory.IndexOfByPredicate([&](const FParityItem& Item) {
        return Item.RefKey == RefKey && Item.BaseKey.Equals(Key, ESearchCase::IgnoreCase);
    });
    if (Index == INDEX_NONE) return false;
    State.Inventory.RemoveAt(Index);
    State.MuseumItems.Add(Number, 2);
    ++State.MuseumContributions;
    State.bMuseumTarget = false;
    RequestSE38Stage(19 + Number);
    return true;
}

bool UParityState::PlaceMuseumItem(int32 Number)
{
    if (Number < 1 || Number > 12 || State.MuseumItems.FindRef(Number) != 2) return false;
    State.MuseumItems.Add(Number, 3);
    bool bAllPlaced = true;
    for (int32 I = 1; I <= 12; ++I) bAllPlaced = bAllPlaced && State.MuseumItems.FindRef(I) == 3;
    if (bAllPlaced && !IsSE38StageDone(200)) RequestSE38Stage(200);
    return true;
}

bool UParityState::NotifyUnaDeath()
{
    for (const FParityNPC& NPC : State.NPCs)
    {
        if (NPC.RefKey.Equals(TEXT("Oblivion.esm:01586E"), ESearchCase::IgnoreCase) && NPC.bDead)
            return RequestSE38Stage(190);
    }
    return false;
}
