#include "ParityAtlas.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"
#include "Containers/Set.h"

namespace
{
    bool bAttempted=false;
    TArray<FParityPortal> Portals;
    TMap<FString,FVector> Origins;
    TSet<FString> ProbeOnlyCells;
    FVector Position(const TArray<TSharedPtr<FJsonValue>>& A)
    {
        return A.Num()>=3 ? FVector(A[0]->AsNumber(),-A[1]->AsNumber(),A[2]->AsNumber())*1.42875 : FVector::ZeroVector;
    }
}
bool FParityAtlas::Load()
{
    if (bAttempted) return !Portals.IsEmpty();
    bAttempted=true; FString Json; TSharedPtr<FJsonObject> Root;
    if (!FFileHelper::LoadFileToString(Json,*(FPaths::ProjectContentDir()/TEXT("ParityData/Atlas/world-atlas.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Root) || !Root.IsValid()) return false;
    const TArray<TSharedPtr<FJsonValue>>* Rows=nullptr;
    if (!Root->TryGetArrayField(TEXT("portals"),Rows)) return false;
    for (const auto& Value : *Rows)
    {
        auto O=Value->AsObject(); if (!O) continue;
        const TArray<TSharedPtr<FJsonValue>> *Src=nullptr,*Dst=nullptr;
        if (!O->TryGetArrayField(TEXT("source"),Src) || !O->TryGetArrayField(TEXT("arrival"),Dst) || Src->Num()<6 || Dst->Num()<6) continue;
        FParityPortal P; P.RefKey=O->GetStringField(TEXT("ref")); P.BaseKey=O->GetStringField(TEXT("base"));
        P.CellKey=O->GetStringField(TEXT("cell")); P.CellName=O->GetStringField(TEXT("cell_name"));
        P.DestinationRefKey=O->GetStringField(TEXT("destination_ref")); P.DestinationCellKey=O->GetStringField(TEXT("destination_cell")); P.DestinationName=O->GetStringField(TEXT("destination_name"));
        // The winning exterior door ref lives in the Tamriel persistent reference bucket,
        // but its geographic CELL winner is 005F4E at grid (5, 11).
        if (P.RefKey==TEXT("Oblivion.esm:0355F0")) { P.CellKey=TEXT("Oblivion.esm:005F4E"); P.CellName=TEXT("ICWaterFrontBloatedFloatEntrance"); }
        if (P.DestinationRefKey==TEXT("Oblivion.esm:0355F0")) { P.DestinationCellKey=TEXT("Oblivion.esm:005F4E"); P.DestinationName=TEXT("ICWaterFrontBloatedFloatEntrance"); }
        P.Source=Position(*Src); P.Arrival=Position(*Dst); P.ArrivalRotation=FRotator(0,FMath::RadiansToDegrees((*Dst)[5]->AsNumber())-90.0,0);
        Portals.Add(P);
        if (!Origins.Contains(P.CellKey)) Origins.Add(P.CellKey,P.Source-FVector(0,0,110));
    }
    for (const FParityPortal& P : Portals) if (!Origins.Contains(P.DestinationCellKey)) Origins.Add(P.DestinationCellKey,P.Arrival-FVector(0,0,96));
    FString ExtraJson; TSharedPtr<FJsonObject> ExtraRoot;
    if (FFileHelper::LoadFileToString(ExtraJson,*(FPaths::ProjectContentDir()/TEXT("ParityData/Atlas/cell-origins.json"))) &&
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ExtraJson),ExtraRoot) && ExtraRoot.IsValid())
    {
        const TArray<TSharedPtr<FJsonValue>>* ExtraCells=nullptr;
        if (ExtraRoot->TryGetArrayField(TEXT("cells"),ExtraCells)) for (const auto& Value:*ExtraCells)
        {
            auto O=Value->AsObject(); if (!O) continue;
            FString Key; const TArray<TSharedPtr<FJsonValue>>* XYZ=nullptr;
            if (!O->TryGetStringField(TEXT("key"),Key) || !O->TryGetArrayField(TEXT("origin_ue_cm"),XYZ) || XYZ->Num()<3) continue;
            Origins.Add(Key,FVector((*XYZ)[0]->AsNumber(),(*XYZ)[1]->AsNumber(),(*XYZ)[2]->AsNumber()));
            bool bProbeOnly=false; O->TryGetBoolField(TEXT("probe_only"),bProbeOnly);
            if (bProbeOnly) ProbeOnlyCells.Add(Key);
        }
    }
    // Keep old saved Atlas:023777 keys loadable through their original origin, but do not
    // advertise that persistent storage bucket as a geographic travel destination.
    ProbeOnlyCells.Add(TEXT("Oblivion.esm:023777"));
    return !Portals.IsEmpty();
}
bool FParityAtlas::HasCell(const FString& Cell) { Load(); return Origins.Contains(Cell); }
FString FParityAtlas::CellName(const FString& Cell)
{
    Load();
    for (const FParityPortal& Portal : Portals)
    {
        if (Portal.CellKey==Cell && !Portal.CellName.IsEmpty()) return Portal.CellName;
        if (Portal.DestinationCellKey==Cell && !Portal.DestinationName.IsEmpty()) return Portal.DestinationName;
    }
    return FString();
}
TArray<FParityPortal> FParityAtlas::InCell(const FString& Cell) { Load(); return Portals.FilterByPredicate([&](const FParityPortal& P){return P.CellKey==Cell;}); }
bool FParityAtlas::FindPortal(const FString& Ref,FParityPortal& Out) { Load(); if (const FParityPortal* P=Portals.FindByPredicate([&](const FParityPortal& X){return X.RefKey==Ref;})) { Out=*P; return true; } return false; }
FVector FParityAtlas::CellOrigin(const FString& Cell) { Load(); if (const FVector* O=Origins.Find(Cell)) return *O; return FVector::ZeroVector; }
TArray<FString> FParityAtlas::Cells() { Load(); TArray<FString> Keys; Origins.GetKeys(Keys); Keys.RemoveAll([](const FString& Key){return ProbeOnlyCells.Contains(Key);}); Keys.Sort(); return Keys; }
