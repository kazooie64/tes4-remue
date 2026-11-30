#include "ParityState.h"
#include "Kismet/GameplayStatics.h"
#include "ParityAtlas.h"
#include "ParityWorld.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

namespace
{
    const TCHAR* SkillKeys[] = {
        TEXT("armorer"), TEXT("athletics"), TEXT("blade"), TEXT("block"), TEXT("blunt"),
        TEXT("hand_to_hand"), TEXT("heavy_armor"), TEXT("alchemy"), TEXT("alteration"),
        TEXT("conjuration"), TEXT("destruction"), TEXT("illusion"), TEXT("mysticism"),
        TEXT("restoration"), TEXT("acrobatics"), TEXT("light_armor"), TEXT("marksman"),
        TEXT("mercantile"), TEXT("security"), TEXT("sneak"), TEXT("speechcraft")
    };
    const int32 ObservedNewGameRanks[] = {30,18,35,34,22,15,43,7,26,5,28,5,5,17,20,14,12,15,10,12,36};
    const TCHAR* SkillLabels[] = {
        TEXT("Armorer"), TEXT("Athletics"), TEXT("Blade"), TEXT("Block"), TEXT("Blunt"),
        TEXT("Hand to Hand"), TEXT("Heavy Armor"), TEXT("Alchemy"), TEXT("Alteration"),
        TEXT("Conjuration"), TEXT("Destruction"), TEXT("Illusion"), TEXT("Mysticism"),
        TEXT("Restoration"), TEXT("Acrobatics"), TEXT("Light Armor"), TEXT("Marksman"),
        TEXT("Mercantile"), TEXT("Security"), TEXT("Sneak"), TEXT("Speechcraft")
    };

    bool ValidSkillRanks(const TArray<FParitySkill>& Skills)
    {
        if (Skills.Num()!=UE_ARRAY_COUNT(SkillKeys)) return false;
        for (int32 I=0; I<UE_ARRAY_COUNT(SkillKeys); ++I)
            if (Skills[I].SkillKey!=SkillKeys[I] || Skills[I].Rank<0 || Skills[I].Rank>100) return false;
        return true;
    }

    bool NormalizeSkillState(FParitySnapshot& Snapshot)
    {
        if (Snapshot.SkillSchemaVersion==0 && Snapshot.Skills.IsEmpty())
        {
            Snapshot.Skills=UParityState::ObservedNewGameSkillRanks();
            Snapshot.SkillSchemaVersion=1;
            return true;
        }
        return Snapshot.SkillSchemaVersion==1 && ValidSkillRanks(Snapshot.Skills);
    }

    bool IsValidTrainingState(const FParitySnapshot& Snapshot)
    {
        return Snapshot.TrainingStateSchemaVersion==1 && Snapshot.PlayerGold>=0 &&
            Snapshot.TrainingLevel==Snapshot.Level && Snapshot.TrainingLessonsUsedThisLevel>=0 &&
            Snapshot.TrainingLessonsUsedThisLevel<=5 && !Snapshot.Inventory.ContainsByPredicate([](const FParityItem& Item){
                return Item.BaseKey==TEXT("Oblivion.esm:00000F") || Item.BaseKey==TEXT("00000F");
            });
    }

    bool NormalizeTrainingState(FParitySnapshot& Snapshot)
    {
        // Migrate only the exact all-default training shape. Older candidate slots
        // keep their pending-only progression until a numeric award arrives.
        if (Snapshot.TrainingStateSchemaVersion==0 && Snapshot.PlayerGold==0 &&
            Snapshot.TrainingLevel==0 && Snapshot.TrainingLessonsUsedThisLevel==0)
        {
            Snapshot.TrainingStateSchemaVersion=1;
            Snapshot.TrainingLevel=Snapshot.Level;
        }
        return IsValidTrainingState(Snapshot) && UParityState::NormalizeProgressionState(Snapshot);
    }

    FString SaveFilename(const FString& SlotName)
    {
        return FPaths::ProjectSavedDir()/TEXT("SaveGames")/(SlotName+TEXT(".sav"));
    }

    bool HasUnrealSaveHeader(const FString& SlotName)
    {
        TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*SaveFilename(SlotName)));
        if (!Reader || Reader->TotalSize()<24) return false;
        uint32 Magic=0;
        *Reader << Magic;
        return !Reader->IsError() && Magic==0x53415647; // little-endian "GVAS"
    }

#if PLATFORM_WINDOWS
    struct FScopedSaveSlotMutex
    {
        HANDLE Handle = nullptr;
        bool bAcquired = false;
        int32 Error = 0;

        explicit FScopedSaveSlotMutex(const FString& FinalPath)
        {
            FString NormalizedPath=FPaths::ConvertRelativePathToFull(FinalPath);
            FPaths::NormalizeFilename(NormalizedPath);
            NormalizedPath.ToLowerInline();
            const FString MutexName=TEXT("Local\\OblivionParitySlot_")+FMD5::HashAnsiString(*NormalizedPath);
            Handle=CreateMutexW(nullptr,false,*MutexName);
            if (!Handle)
            {
                Error=static_cast<int32>(GetLastError());
                return;
            }
            const DWORD WaitResult=WaitForSingleObject(Handle,INFINITE);
            bAcquired=WaitResult==WAIT_OBJECT_0 || WaitResult==WAIT_ABANDONED;
            if (!bAcquired) Error=static_cast<int32>(GetLastError());
        }

        ~FScopedSaveSlotMutex()
        {
            if (bAcquired) ReleaseMutex(Handle);
            if (Handle) CloseHandle(Handle);
        }
    };
#endif
}

FString UParityState::SlotName(int32 Slot)
{
    return Slot == 1 || Slot == 2 ? FString::Printf(TEXT("OblivionParitySlot%d"), Slot) : FString();
}

FString UParityState::LocationDisplayLabel(const FString& PlayerCell)
{
    if (PlayerCell==TEXT("0002C1C1")) return TEXT("Adrian Decanius' House");
    if (PlayerCell==TEXT("ElvenGardensStreet")) return TEXT("Elven Gardens");
    if (PlayerCell==TEXT("Oblivion.esm:0560A4")) return TEXT("Count's Arms");
    if (PlayerCell==TEXT("DLCBattlehornCastle.esp:00131F")) return TEXT("Battlehorn Castle");
    if (PlayerCell==TEXT("MuseumInspection")) return TEXT("Museum inspection");
    if (PlayerCell==TEXT("TamrielLandscape")) return TEXT("Tamriel");

    const FString Cell=PlayerCell.StartsWith(TEXT("Atlas:")) ? PlayerCell.Mid(6) : PlayerCell;
    if (Cell==TEXT("Oblivion.esm:02C170")) return TEXT("A Fighting Chance");
    if (Cell==TEXT("Oblivion.esm:0477C9")) return TEXT("IC Waterfront Abandoned Shack");
    if (Cell==TEXT("Oblivion.esm:005F4C")) return TEXT("IC Waterfront exterior");
    if (Cell==TEXT("Oblivion.esm:035DB0")) return TEXT("Anvil Lighthouse");
    if (Cell==TEXT("Oblivion.esm:029571")) return TEXT("WarehouseBooks");
    if (Cell==TEXT("Oblivion.esm:0308D3")) return TEXT("Ulfgar Fog-Eye's House");
    const FString EditorName=FParityAtlas::CellName(Cell);
    if (EditorName.IsEmpty()) return TEXT("Unknown location");
    FString Humanized;
    for (int32 I=0; I<EditorName.Len(); ++I)
    {
        const TCHAR Character=EditorName[I];
        if (I>0 && FChar::IsUpper(Character) && FChar::IsLower(EditorName[I-1])) Humanized.AppendChar(TEXT(' '));
        Humanized.AppendChar(Character);
    }
    return Humanized;
}

void UParityState::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    State.Skills=ObservedNewGameSkillRanks();
    State.SkillSchemaVersion=1;
    State.Attributes=ObservedNewGameAttributes();
    State.TrainingStateSchemaVersion=1;
    State.PlayerGold=0;
    State.TrainingLevel=State.Level;
    State.TrainingLessonsUsedThisLevel=0;
    State.ProgressionStateSchemaVersion=1;
    State.LevelingExperiencePool=0.f;
    State.LegacyPendingLevelAwards=0;
    State.bLevelUpPending=false;
    State.BookKnowledgeSchemaVersion=1;
}

void UParityState::NewGame()
{
    State = FParitySnapshot();
    State.Skills = ObservedNewGameSkillRanks();
    State.SkillSchemaVersion = 1;
    State.Attributes = ObservedNewGameAttributes();
    State.TrainingStateSchemaVersion=1;
    State.PlayerGold=0;
    State.TrainingLevel=State.Level;
    State.TrainingLessonsUsedThisLevel=0;
    State.ProgressionStateSchemaVersion=1;
    State.LevelingExperiencePool=0.f;
    State.LegacyPendingLevelAwards=0;
    State.bLevelUpPending=false;
    State.BookKnowledgeSchemaVersion=1;
}

TArray<FParitySkill> UParityState::ObservedNewGameSkillRanks()
{
    TArray<FParitySkill> Skills;
    Skills.Reserve(UE_ARRAY_COUNT(SkillKeys));
    for (int32 I=0; I<UE_ARRAY_COUNT(SkillKeys); ++I)
    {
        FParitySkill Skill;
        Skill.SkillKey=SkillKeys[I];
        Skill.Rank=ObservedNewGameRanks[I];
        Skills.Add(MoveTemp(Skill));
    }
    return Skills;
}

TMap<FString,int32> UParityState::ObservedNewGameAttributes()
{
    // Build 19115871 level-1 Ragnarock values, cross-read from the retained
    // Great Forest save used with the same reconstructed skill baseline.
    static const TCHAR* Names[]={TEXT("Strength"),TEXT("Intelligence"),TEXT("Willpower"),TEXT("Agility"),
        TEXT("Speed"),TEXT("Endurance"),TEXT("Personality"),TEXT("Luck")};
    static const int32 Values[]={55,40,40,30,30,55,50,50};
    TMap<FString,int32> Attributes;
    for (int32 I=0;I<UE_ARRAY_COUNT(Names);++I) Attributes.Add(Names[I],Values[I]);
    return Attributes;
}

FString UParityState::SkillDisplayName(const FString& SkillKey)
{
    for (int32 I=0; I<UE_ARRAY_COUNT(SkillKeys); ++I)
        if (SkillKey==SkillKeys[I]) return SkillLabels[I];
    return FString();
}

bool UParityState::SaveSlot(int32 Slot)
{
    const FString StopMarker=MoveTemp(SaveWriterTestStopMarker);
    const FString ReadyMarker=MoveTemp(SaveWriterTestReadyMarker);
    const FString WaitForCommitFile=MoveTemp(SaveWriterTestWaitForCommitFile);
    SaveWriterTestStopMarker.Empty();
    SaveWriterTestReadyMarker.Empty();
    SaveWriterTestWaitForCommitFile.Empty();
    return SaveSlotInternal(Slot,StopMarker,ReadyMarker,WaitForCommitFile);
}

bool UParityState::SaveSlotInternal(int32 Slot,const FString& StopBeforeCommitMarker,const FString& ReadyMarker,const FString& WaitForCommitFile)
{
    LastSaveWriterStage=TEXT("validate");
    LastSaveWriterError=0;
    bool bActorStateCaptured = true;
    if (UWorld* World=GetWorld())
        for (TActorIterator<AParityWorld> It(World); It; ++It) { bActorStateCaptured=It->CapturePlacedActors(); break; }
    const FString Name = SlotName(Slot);
    const FString LocationLabel=LocationDisplayLabel(State.PlayerCell);
    if (!NormalizeBookKnowledge(State) || !bActorStateCaptured || Name.IsEmpty() || State.Level<1 || State.PlayerCell.IsEmpty() || LocationLabel.IsEmpty() || State.SkillSchemaVersion!=1 || !ValidSkillRanks(State.Skills) || !IsValidTrainingState(State) || !IsValidProgressionState(State) ||
        !State.PlayerTransform.IsValid() || State.NPCs.ContainsByPredicate([](const FParityNPC& N){return !IsValidPlacedNPCRecord(N);})) return false;
    UParitySaveGame* Save = Cast<UParitySaveGame>(UGameplayStatics::CreateSaveGameObject(UParitySaveGame::StaticClass()));
    if (!Save) return false;
    Save->Snapshot = State;
    Save->SavedAtUtcTicks = FDateTime::UtcNow().GetTicks();
    Save->PreviewSchemaVersion=1;
    Save->PreviewLevel=State.Level;
    Save->PreviewLocationKey=State.PlayerCell;
    Save->PreviewLocationLabel=LocationLabel;

    const FString TempName=Name+TEXT(".stage");
    const FString TempPath=SaveFilename(TempName);
    const FString FinalPath=SaveFilename(Name);
    const FString BackupPath=SaveFilename(Name+TEXT(".backup.")+FGuid::NewGuid().ToString(EGuidFormats::Digits));
    const FString SaveDirectory=FPaths::GetPath(FinalPath);
    IFileManager::Get().MakeDirectory(*SaveDirectory,true);

    TArray<uint8> ExpectedBytes;
    if (!UGameplayStatics::SaveGameToMemory(Save,ExpectedBytes) || ExpectedBytes.IsEmpty())
    {
        LastSaveWriterStage=TEXT("serialize_memory_failed");
        return false;
    }

    if (!ReadyMarker.IsEmpty())
    {
        const FString ReadyText=FString::Printf(TEXT("stage=snapshot_prepared_before_slot_mutex\r\nslot=%d\r\nfinal=%s\r\ntemporary=%s\r\n"),Slot,*FinalPath,*TempPath);
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(ReadyMarker),true);
        if (!FFileHelper::SaveStringToFile(ReadyText,*ReadyMarker,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        {
            LastSaveWriterStage=TEXT("concurrent_ready_marker_write_failed");
            return false;
        }
    }
    if (!WaitForCommitFile.IsEmpty())
    {
        LastSaveWriterStage=TEXT("waiting_for_concurrent_commit_gate");
        while (!FPaths::FileExists(WaitForCommitFile)) FPlatformProcess::Sleep(0.01f);
    }

#if PLATFORM_WINDOWS
    FScopedSaveSlotMutex CommitMutex(FinalPath);
    if (!CommitMutex.bAcquired)
    {
        LastSaveWriterStage=TEXT("commit_mutex_acquire_failed");
        LastSaveWriterError=CommitMutex.Error;
        return false;
    }
#endif

    // The per-final-slot mutex is held from here through final readback or rollback.
    // This fixed staging name can therefore be removed safely after an interrupted run.
    UGameplayStatics::DeleteGameInSlot(TempName,0);
    if (!UGameplayStatics::SaveGameToSlot(Save,TempName,0))
    {
        LastSaveWriterStage=TEXT("temporary_slot_write_failed");
        UGameplayStatics::DeleteGameInSlot(TempName,0);
        return false;
    }
    LastSaveWriterStage=TEXT("temporary_slot_written");

    UParitySaveGame* TempReadBack=Cast<UParitySaveGame>(UGameplayStatics::LoadGameFromSlot(TempName,0));
    TArray<uint8> TempBytes;
    const bool bTempValid=TempReadBack && TempReadBack->FormatVersion==1 &&
        TempReadBack->PreviewSchemaVersion==1 && TempReadBack->PreviewLevel==State.Level &&
        TempReadBack->PreviewLocationKey==State.PlayerCell && TempReadBack->PreviewLocationLabel==LocationLabel &&
        UGameplayStatics::SaveGameToMemory(TempReadBack,TempBytes) && TempBytes==ExpectedBytes;
    if (!bTempValid)
    {
        LastSaveWriterStage=TEXT("temporary_slot_readback_failed");
        UGameplayStatics::DeleteGameInSlot(TempName,0);
        return false;
    }
    LastSaveWriterStage=TEXT("temporary_slot_validated");

    if (!StopBeforeCommitMarker.IsEmpty())
    {
        const FString MarkerText=FString::Printf(TEXT("stage=temporary_slot_validated_before_commit\r\nslot=%d\r\nfinal=%s\r\ntemporary=%s\r\n"),Slot,*FinalPath,*TempPath);
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(StopBeforeCommitMarker),true);
        if (!FFileHelper::SaveStringToFile(MarkerText,*StopBeforeCommitMarker,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        {
            LastSaveWriterStage=TEXT("interruption_marker_write_failed");
            UGameplayStatics::DeleteGameInSlot(TempName,0);
            return false;
        }
        LastSaveWriterStage=TEXT("paused_before_commit_for_interruption_test");
        for (;;) FPlatformProcess::Sleep(0.25f);
    }

    bool bHadDestination=IFileManager::Get().FileExists(*FinalPath);
    bool bCommitted=false;
#if PLATFORM_WINDOWS
    HANDLE TempHandle=CreateFileW(*TempPath,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (TempHandle==INVALID_HANDLE_VALUE)
    {
        LastSaveWriterStage=TEXT("temporary_flush_open_failed");
        LastSaveWriterError=static_cast<int32>(GetLastError());
        UGameplayStatics::DeleteGameInSlot(TempName,0);
        return false;
    }
    const BOOL bFlushed=FlushFileBuffers(TempHandle);
    const DWORD FlushError=bFlushed ? ERROR_SUCCESS : GetLastError();
    CloseHandle(TempHandle);
    if (!bFlushed)
    {
        LastSaveWriterStage=TEXT("temporary_flush_failed");
        LastSaveWriterError=static_cast<int32>(FlushError);
        UGameplayStatics::DeleteGameInSlot(TempName,0);
        return false;
    }

    if (bHadDestination)
    {
        bCommitted=ReplaceFileW(*FinalPath,*TempPath,*BackupPath,0,nullptr,nullptr)!=0;
        if (!bCommitted) LastSaveWriterError=static_cast<int32>(GetLastError());
    }
    else
    {
        bCommitted=MoveFileExW(*TempPath,*FinalPath,MOVEFILE_WRITE_THROUGH)!=0;
        if (!bCommitted)
        {
            const DWORD MoveError=GetLastError();
            LastSaveWriterError=static_cast<int32>(MoveError);
            if (MoveError==ERROR_ALREADY_EXISTS || MoveError==ERROR_FILE_EXISTS)
            {
                bHadDestination=IFileManager::Get().FileExists(*FinalPath);
                if (bHadDestination)
                {
                    bCommitted=ReplaceFileW(*FinalPath,*TempPath,*BackupPath,0,nullptr,nullptr)!=0;
                    if (!bCommitted) LastSaveWriterError=static_cast<int32>(GetLastError());
                }
            }
        }
    }
#else
    bCommitted=UGameplayStatics::SaveGameToSlot(Save,Name,0);
#endif
    if (!bCommitted)
    {
        LastSaveWriterStage=TEXT("atomic_commit_failed");
        UGameplayStatics::DeleteGameInSlot(TempName,0);
        return false;
    }
    LastSaveWriterStage=TEXT("atomic_commit_succeeded");

    SlotPreviewTextCache.Remove(Slot);
    UParitySaveGame* FinalReadBack=Cast<UParitySaveGame>(UGameplayStatics::LoadGameFromSlot(Name,0));
    TArray<uint8> FinalBytes;
    FParitySlotPreview ReadBack;
    const bool bFinalValid=FinalReadBack && FinalReadBack->FormatVersion==1 &&
        UGameplayStatics::SaveGameToMemory(FinalReadBack,FinalBytes) && FinalBytes==ExpectedBytes &&
        ReadSlotPreview(Slot,ReadBack) && ReadBack.SchemaVersion==1 && !ReadBack.bDerivedFromLegacySnapshot;
    if (!bFinalValid)
    {
        LastSaveWriterStage=TEXT("final_readback_failed");
#if PLATFORM_WINDOWS
        if (bHadDestination && IFileManager::Get().FileExists(*BackupPath))
        {
            const FString FailedPath=SaveFilename(Name+TEXT(".failed.")+FGuid::NewGuid().ToString(EGuidFormats::Digits));
            if (ReplaceFileW(*FinalPath,*BackupPath,*FailedPath,0,nullptr,nullptr))
                DeleteFileW(*FailedPath);
            else
            {
                LastSaveWriterStage=TEXT("rollback_failed_old_copy_preserved_in_backup");
                LastSaveWriterError=static_cast<int32>(GetLastError());
            }
        }
        else if (!bHadDestination)
            DeleteFileW(*FinalPath);
#endif
        return false;
    }

#if PLATFORM_WINDOWS
    if (bHadDestination && IFileManager::Get().FileExists(*BackupPath) && !DeleteFileW(*BackupPath))
        LastSaveWriterStage=TEXT("committed_backup_cleanup_failed");
    else
        LastSaveWriterStage=TEXT("committed_verified");
#else
    UGameplayStatics::DeleteGameInSlot(TempName,0);
    LastSaveWriterStage=TEXT("committed_verified_non_windows_fallback");
#endif
    return true;
}

bool UParityState::LoadSlot(int32 Slot)
{
    return LoadSlotIf(Slot,[](const FParitySnapshot&){ return true; });
}

bool UParityState::LoadSlotIf(int32 Slot,TFunctionRef<bool(const FParitySnapshot&)> Accept)
{
    const FString Name = SlotName(Slot);
    if (Name.IsEmpty() || !HasUnrealSaveHeader(Name)) return false;
    const UParitySaveGame* Save = Cast<UParitySaveGame>(UGameplayStatics::LoadGameFromSlot(Name, 0));
    if (!Save || Save->FormatVersion != 1 || !Save->Snapshot.PlayerTransform.IsValid()) return false;
    FParitySnapshot Loaded=Save->Snapshot;
    // FormatVersion 1 candidate saves predate SkillSchemaVersion. Only those saves
    // (schema 0 and empty array) migrate to this character's observed new-game baseline.
    if (!NormalizeSkillState(Loaded) || !NormalizeTrainingState(Loaded) || !NormalizeBookKnowledge(Loaded) || Loaded.NPCs.ContainsByPredicate([](const FParityNPC& N){return !IsValidPlacedNPCRecord(N);}) || !Accept(Loaded)) return false;
    State = MoveTemp(Loaded);
    return true;
}

void UParityState::RestoreSnapshotAfterRejectedLoad(const FParitySnapshot& Snapshot)
{
    State = Snapshot;
}

int32 UParityState::NewestPlayableSlot(TFunctionRef<bool(const FParitySnapshot&)> Accept) const
{
    int32 BestSlot=0;
    int64 BestTicks=0;
    for (int32 Slot=1; Slot<=2; ++Slot)
    {
        const FString Name=SlotName(Slot);
        if (!HasUnrealSaveHeader(Name)) continue;
        const UParitySaveGame* Save=Cast<UParitySaveGame>(UGameplayStatics::LoadGameFromSlot(Name,0));
        if (!Save || Save->FormatVersion!=1 || !Save->Snapshot.PlayerTransform.IsValid()) continue;
        FParitySnapshot Candidate=Save->Snapshot;
        if (!NormalizeSkillState(Candidate) || !NormalizeTrainingState(Candidate) || !NormalizeBookKnowledge(Candidate) || Candidate.NPCs.ContainsByPredicate([](const FParityNPC& N){return !IsValidPlacedNPCRecord(N);}) || !Accept(Candidate)) continue;
        int64 SavedTicks=Save->SavedAtUtcTicks;
        if (SavedTicks<=0)
        {
            SavedTicks=IFileManager::Get().GetTimeStamp(*SaveFilename(Name)).GetTicks();
        }
        if (BestSlot==0 || SavedTicks>BestTicks || (SavedTicks==BestTicks && Slot>BestSlot))
        {
            BestSlot=Slot;
            BestTicks=SavedTicks;
        }
    }
    return BestSlot;
}

bool UParityState::ReadSlotPreview(int32 Slot,FParitySlotPreview& Out) const
{
    Out=FParitySlotPreview();
    const FString Name=SlotName(Slot);
    if (Name.IsEmpty() || !HasUnrealSaveHeader(Name)) return false;
    const UParitySaveGame* Save=Cast<UParitySaveGame>(UGameplayStatics::LoadGameFromSlot(Name,0));
    FParitySnapshot Validated=Save ? Save->Snapshot : FParitySnapshot();
    if (!Save || Save->FormatVersion!=1 || Save->Snapshot.Level<1 || Save->Snapshot.PlayerCell.IsEmpty() ||
        Save->Snapshot.NPCs.ContainsByPredicate([](const FParityNPC& N){return !IsValidPlacedNPCRecord(N);}) ||
        !Save->Snapshot.PlayerTransform.IsValid() || !NormalizeBookKnowledge(Validated) || !NormalizeSkillState(Validated) || !NormalizeTrainingState(Validated)) return false;

    FParitySnapshot ValidatedSnapshot=Save->Snapshot;
    if (!NormalizeSkillState(ValidatedSnapshot) || !NormalizeTrainingState(ValidatedSnapshot)) return false;

    if (Save->PreviewSchemaVersion==0)
    {
        if (Save->PreviewLevel!=0 || !Save->PreviewLocationKey.IsEmpty() || !Save->PreviewLocationLabel.IsEmpty()) return false;
        Out.SchemaVersion=0;
        Out.Level=Save->Snapshot.Level;
        Out.LocationKey=Save->Snapshot.PlayerCell;
        Out.LocationLabel=LocationDisplayLabel(Out.LocationKey);
        Out.bDerivedFromLegacySnapshot=true;
        return !Out.LocationLabel.IsEmpty();
    }
    if (Save->PreviewSchemaVersion!=1 || Save->PreviewLevel!=Save->Snapshot.Level ||
        Save->PreviewLocationKey!=Save->Snapshot.PlayerCell || Save->PreviewLocationLabel.IsEmpty() ||
        Save->PreviewLocationLabel!=LocationDisplayLabel(Save->PreviewLocationKey)) return false;

    Out.SchemaVersion=Save->PreviewSchemaVersion;
    Out.Level=Save->PreviewLevel;
    Out.LocationKey=Save->PreviewLocationKey;
    Out.LocationLabel=Save->PreviewLocationLabel;
    return true;
}

FString UParityState::SlotPreviewText(int32 Slot)
{
    if (const FString* Cached=SlotPreviewTextCache.Find(Slot)) return *Cached;
    FString Text;
    if (!SlotExists(Slot)) Text=TEXT("Empty");
    else
    {
        FParitySlotPreview Preview;
        Text=ReadSlotPreview(Slot,Preview)
            ? FString::Printf(TEXT("Level %d | %s"),Preview.Level,*Preview.LocationLabel)
            : TEXT("Saved game | preview unavailable");
    }
    SlotPreviewTextCache.Add(Slot,Text);
    return Text;
}

bool UParityState::SlotExists(int32 Slot) const
{
    const FString Name = SlotName(Slot);
    return !Name.IsEmpty() && UGameplayStatics::DoesSaveGameExist(Name, 0);
}

void UParityState::SetPlayer(const FString& Cell, const FTransform& Transform)
{
    State.PlayerCell = Cell;
    State.PlayerTransform = Transform;
}

bool UParityState::AddItem(const FParityItem& Item)
{
    // Candidate inventory rows do not encode stack counts. Gold001 has one scalar
    // balance so a duplicate item representation cannot diverge from PlayerGold.
    if (Item.RefKey.IsEmpty() || Item.BaseKey.IsEmpty() || Item.BaseKey==TEXT("Oblivion.esm:00000F") ||
        Item.BaseKey==TEXT("00000F") || State.CollectedRefs.Contains(Item.RefKey)) return false;
    for (const FParityItem& Existing : State.Inventory)
        if (Existing.RefKey == Item.RefKey) return false;
    State.Inventory.Add(Item);
    State.CollectedRefs.Add(Item.RefKey);
    for (int32 Number = 1; Number <= 12; ++Number)
    {
        if (Item.BaseKey.Equals(MuseumItemBaseKey(Number), ESearchCase::IgnoreCase) &&
            State.SE38Stage > 0 && State.MuseumItems.FindRef(Number) == 0)
        {
            RequestSE38Stage(49 + Number);
            break;
        }
    }
    return true;
}

bool UParityState::RemoveItem(const FString& RefKey)
{
    return State.Inventory.RemoveAll([&RefKey](const FParityItem& Item) { return Item.RefKey == RefKey; }) > 0;
}

bool UParityState::SetNPC(const FParityNPC& NPC)
{
    if (NPC.RefKey.IsEmpty() || !IsValidPlacedNPCRecord(NPC)) return false;
    for (FParityNPC& Existing : State.NPCs)
    {
        if (Existing.RefKey == NPC.RefKey) { Existing = NPC; return true; }
    }
    State.NPCs.Add(NPC);
    return true;
}

void UParityState::SetQuestStage(const FString& QuestKey, int32 Stage)
{
    if (!QuestKey.IsEmpty()) State.QuestStages.Add(QuestKey, Stage);
}

int32 UParityState::GetQuestStage(const FString& QuestKey) const
{
    return State.QuestStages.FindRef(QuestKey);
}

void UParityState::SetGameClock(int32 Weekday, int32 MinuteOfDay)
{
    State.GameWeekday = FMath::Clamp(Weekday, 0, 6);
    State.GameMinuteOfDay = FMath::Clamp(MinuteOfDay, 0, 1439);
    State.GameClockRemainderSeconds = 0.f;
}

bool UParityState::AdvanceGameClock(float RealSeconds, float GameSecondsPerRealSecond)
{
    if (!FMath::IsFinite(RealSeconds) || !FMath::IsFinite(GameSecondsPerRealSecond) ||
        RealSeconds <= 0.f || GameSecondsPerRealSecond <= 0.f) return false;
    State.GameClockRemainderSeconds += RealSeconds * GameSecondsPerRealSecond;
    const int32 WholeMinutes = FMath::FloorToInt(State.GameClockRemainderSeconds / 60.f);
    if (WholeMinutes <= 0) return false;
    State.GameClockRemainderSeconds -= WholeMinutes * 60.f;
    const int32 TotalMinutes = State.GameMinuteOfDay + WholeMinutes;
    State.GameMinuteOfDay = TotalMinutes % 1440;
    State.GameWeekday = (State.GameWeekday + TotalMinutes / 1440) % 7;
    return true;
}

void UParityState::MarkScheduleEvaluation()
{
    ++State.ScheduleReevaluationCount;
}

bool UParityState::IsValidPlacedNPCRecord(const FParityNPC& NPC)
{
    // Unknown legacy fixture rows remain byte-compatible; this validation is scoped to
    // the single source-bound placed actor supported by this offline implementation.
    if (NPC.RefKey != TEXT("Oblivion.esm:00BC82")) return true;
    const FVector Location = NPC.Transform.GetLocation();
    const FQuat Rotation = NPC.Transform.GetRotation();
    const FVector Scale = NPC.Transform.GetScale3D();
    const bool bFiniteTransform = NPC.Transform.IsValid() &&
        FMath::IsFinite(Location.X) && FMath::IsFinite(Location.Y) && FMath::IsFinite(Location.Z) &&
        FMath::IsFinite(Rotation.X) && FMath::IsFinite(Rotation.Y) && FMath::IsFinite(Rotation.Z) && FMath::IsFinite(Rotation.W) &&
        FMath::IsFinite(Scale.X) && FMath::IsFinite(Scale.Y) && FMath::IsFinite(Scale.Z);
    // Older saves identify this placement by reference alone.
    return (NPC.BaseKey.IsEmpty() || NPC.BaseKey == TEXT("Oblivion.esm:00A27B")) &&
        NPC.Cell == TEXT("Oblivion.esm:0308D3") && bFiniteTransform &&
        FMath::IsFinite(NPC.Health) && NPC.Health >= 0.f && NPC.Health <= 100000.f;
}

bool UParityState::SetProgression(int32 Level, const TMap<FString, int32>& Attributes)
{
    if (Level < 1) return false;
    if (Level!=State.Level)
    {
        State.TrainingLessonsUsedThisLevel=0;
        State.TrainingLevel=Level;
        State.TrainingStateSchemaVersion=1;
    }
    State.Level = Level;
    State.Attributes = Attributes;
    return RefreshLevelUpPendingFromExperience();
}

bool UParityState::IsSE38StageDone(int32 Stage) const
{
    return State.SE38Done.Contains(Stage);
}

bool UParityState::RequestSE38Stage(int32 Stage)
{
    // Only stages whose SE38 entry handling is represented here are accepted.
    if (!(Stage == 5 || Stage == 10 || (Stage >= 20 && Stage <= 31) ||
          (Stage >= 50 && Stage <= 61) || Stage == 190 || Stage == 200) ||
        State.SE38Done.Contains(Stage)) return false;
    State.SE38Stage = FMath::Max(State.SE38Stage, Stage);
    State.SE38Done.Add(Stage);
    if (Stage == 5)
    {
        State.MuseumItems.Add(13, 3); State.MuseumItems.Add(14, 3); State.MuseumItems.Add(15, 3);
    }
    else if (Stage == 10 || (Stage >= 20 && Stage <= 31) || (Stage >= 50 && Stage <= 61))
    {
        State.SE38JournalKeys.Add(FString::Printf(TEXT("LOC_LE_SE38_STAGE%d_LOG0"), Stage));
        State.SE38Journal.Add(MuseumJournalText(Stage));
        if (Stage >= 50 && Stage <= 61) State.bMuseumTarget = true;
    }
    else if (Stage == 190)
    {
        // Shipped predicates sample the updated stage. Its script requests 200.
        if (State.SE38Stage > 0 && State.SE38Stage < 200)
        {
            State.SE38Journal.Add(MuseumJournalText(190));
            State.SE38JournalKeys.Add(TEXT("LOC_LE_SE38_STAGE190_LOG0"));
            State.bSE38Complete = true;
        }
        RequestSE38Stage(200);
    }
    else if (!IsSE38StageDone(190))
    {
        State.SE38Journal.Add(MuseumJournalText(200));
        State.SE38JournalKeys.Add(TEXT("LOC_LE_SE38_STAGE200_LOG0"));
        State.bSE38Complete = true;
    }
    return true;
}
