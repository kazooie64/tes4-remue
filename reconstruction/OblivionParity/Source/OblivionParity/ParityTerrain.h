#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "ParityTerrain.generated.h"

class UProceduralMeshComponent;
struct FParityTerrainTile
{
    float Heights[1089];
};

// Authored legacy TES4 elevation only; reconstructed material and UE collision.
UCLASS()
class OBLIVIONPARITY_API AParityTerrain : public AActor
{
    GENERATED_BODY()
public:
    AParityTerrain();
    virtual void Tick(float DeltaSeconds) override;
    bool InitializeTerrain(const FVector& InOriginTES);
    bool SampleHeight(int32 CellX, int32 CellY, int32 X, int32 Y, float& OutTES) const;
    FVector TESPositionToWorld(const FVector& PositionTES) const;
    bool WorldPositionToTES(const FVector& PositionWorld, FVector& OutTES) const;
    bool WorldPositionToGrid(const FVector& PositionWorld, FIntPoint& OutGrid) const;
    bool HasGrid(int32 CellX, int32 CellY) const;
    void StreamAroundWorldPosition(const FVector& PositionWorld);
    int32 TileCount() const { return Tiles.Num(); }
    int32 ActiveTileCount() const { return ActiveCount; }
    FIntPoint PlayerTile() const { return FIntPoint(CurrentX,CurrentY); }
    FVector ConversionOriginTES() const { return OriginTES; }
private:
    static int64 Key(int32 X, int32 Y);
    void StreamAround(int32 CellX, int32 CellY);
    FVector OriginTES = FVector::ZeroVector;
    TMap<int64,FParityTerrainTile> Tiles;
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> Mesh;
    int32 CurrentX = MAX_int32, CurrentY = MAX_int32;
    int32 ActiveCount = 0;
};
