#pragma once
#include "CoreMinimal.h"

// Authored placement and XTEL transforms, in UE centimeters after TES conversion.
struct FParityPortal
{
    FString RefKey, BaseKey, CellKey, CellName, DestinationRefKey, DestinationCellKey, DestinationName;
    FVector Source = FVector::ZeroVector;
    FVector Arrival = FVector::ZeroVector;
    FRotator ArrivalRotation = FRotator::ZeroRotator;
};
class OBLIVIONPARITY_API FParityAtlas
{
public:
    static bool Load();
    static bool HasCell(const FString& Cell);
    static FString CellName(const FString& Cell);
    static TArray<FParityPortal> InCell(const FString& Cell);
    static bool FindPortal(const FString& Ref, FParityPortal& Out);
    static FVector CellOrigin(const FString& Cell);
    static TArray<FString> Cells();
};
