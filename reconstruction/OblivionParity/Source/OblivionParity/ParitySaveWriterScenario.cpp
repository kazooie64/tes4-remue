#include "ParityScenario.h"
#include "ParityGame.h"
#include "ParityState.h"
#include "ParityWorld.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "HAL/PlatformMisc.h"

namespace
{
    bool LoadThroughTitle(AParityPlayer& Player,int32 Slot)
    {
        Player.OpenPage(EParityPage::TitleLoad);
        if (!Player.SelectSlot(Slot) || !Player.Confirm() || Player.Page!=EParityPage::TitleLoadConfirm)
            return false;
        return Player.Confirm();
    }

    bool SaveThroughMenu(AParityPlayer& Player,int32 Slot)
    {
        Player.OpenPage(EParityPage::Save);
        return Player.SelectSlot(Slot) && Player.Confirm();
    }

    bool SameSnapshotKeyState(const FParitySnapshot& A,const FParitySnapshot& B)
    {
        return A.Level==B.Level && A.PlayerCell==B.PlayerCell &&
            A.GameWeekday==B.GameWeekday && A.GameMinuteOfDay==B.GameMinuteOfDay &&
            A.PlayerTransform.Equals(B.PlayerTransform);
    }

    bool WriteSaveWriterReport(const FString& Path,const TSharedRef<FJsonObject>& Report,bool bPass)
    {
        Report->SetBoolField(TEXT("passed"),bPass);
        FString Json;
        const bool bSerialized=FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Json));
        const bool bWritten=bSerialized && FFileHelper::SaveStringToFile(Json,*Path,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        FPlatformMisc::RequestExitWithStatus(false,bWritten && bPass ? 0 : 3);
        return bWritten;
    }

    void SetSeedLocation(AParityPlayer& Player,UParityState& State)
    {
        State.SetPlayer(Player.Scene->CurrentCellKey,FTransform(Player.GetControlRotation(),Player.GetActorLocation()));
    }

    void AddStateFields(TSharedRef<FJsonObject> Report,const TCHAR* Prefix,const FParitySnapshot& S)
    {
        const FString P(Prefix);
        Report->SetNumberField(P+TEXT("_level"),S.Level);
        Report->SetStringField(P+TEXT("_cell"),S.PlayerCell);
        Report->SetNumberField(P+TEXT("_weekday"),S.GameWeekday);
        Report->SetNumberField(P+TEXT("_minute_of_day"),S.GameMinuteOfDay);
    }

    bool LoadAndSelectTitleSlot(AParityPlayer& Player,int32 Slot)
    {
        return LoadThroughTitle(Player,Slot) && Player.Page==EParityPage::Play;
    }
}

void RunParitySaveWriterScenario(AParityPlayer& Player,const FString& Phase,const FString& ReportFile)
{
    TSharedRef<FJsonObject> Report=MakeShared<FJsonObject>();
    Report->SetNumberField(TEXT("schema"),1);
    Report->SetStringField(TEXT("phase"),Phase);
    Report->SetStringField(TEXT("scope"),TEXT("isolated current-canonical candidate profile only; all write faults target this disposable UserDir"));
    UParityState* State=Player.State();
    if (!State)
    {
        WriteSaveWriterReport(ReportFile,Report,false);
        return;
    }

    if (Phase==TEXT("savewriterseed"))
    {
        State->NewGame();
        SetSeedLocation(Player,*State);
        State->SetGameClock(0,720);
        const bool Slot1Saved=SaveThroughMenu(Player,1);
        const FParitySnapshot Slot1=State->GetSnapshot();
        State->SetGameClock(2,840);
        const bool Level2=State->SetProgression(2,State->GetSnapshot().Attributes);
        const bool Slot2Saved=Level2 && SaveThroughMenu(Player,2);
        const bool BothSaved=Slot1Saved && Slot2Saved && Player.Page==EParityPage::Play;
        AddStateFields(Report,TEXT("slot1"),Slot1);
        AddStateFields(Report,TEXT("slot2"),State->GetSnapshot());
        Report->SetBoolField(TEXT("slot1_saved_through_menu_confirm"),Slot1Saved);
        Report->SetBoolField(TEXT("slot2_saved_through_menu_confirm"),Slot2Saved);
        Report->SetBoolField(TEXT("slot1_exists"),State->SlotExists(1));
        Report->SetBoolField(TEXT("slot2_exists"),State->SlotExists(2));
        WriteSaveWriterReport(ReportFile,Report,BothSaved);
        return;
    }

    if (Phase==TEXT("savewriterdirectinterrupt"))
    {
        if (!LoadAndSelectTitleSlot(Player,1))
        {
            WriteSaveWriterReport(ReportFile,Report,false);
            return;
        }
        UParitySaveGame* Save=Cast<UParitySaveGame>(UGameplayStatics::LoadGameFromSlot(TEXT("OblivionParitySlot1"),0));
        if (!Save)
        {
            WriteSaveWriterReport(ReportFile,Report,false);
            return;
        }
        // This deliberately exercises the installed Windows generic SaveGameToSlot backend
        // against the final name. The large payload gives the external disposable-profile
        // runner time to kill this process after the file has been truncated and while it grows.
        Save->Snapshot.SE38Done.SetNumZeroed(32*1024*1024);
        const FString Marker=ReportFile+TEXT(".direct-write-ready");
        const FString MarkerText=TEXT("direct SaveGameToSlot to final slot begins after this marker; terminate only this candidate PID after final file changes");
        if (!FFileHelper::SaveStringToFile(MarkerText,*Marker,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        {
            WriteSaveWriterReport(ReportFile,Report,false);
            return;
        }
        UGameplayStatics::SaveGameToSlot(Save,TEXT("OblivionParitySlot1"),0);
        Report->SetStringField(TEXT("unexpected_return"),TEXT("direct writer returned before external interruption"));
        WriteSaveWriterReport(ReportFile,Report,false);
        return;
    }

    if (Phase==TEXT("savewriterinterrupted"))
    {
        const bool Loaded=LoadAndSelectTitleSlot(Player,1);
        if (!Loaded)
        {
            Report->SetBoolField(TEXT("loaded_old_slot_before_interruption"),false);
            WriteSaveWriterReport(ReportFile,Report,false);
            return;
        }
        const FParitySnapshot Before=State->GetSnapshot();
        State->SetGameClock(4,600);
        State->SaveWriterTestStopMarker=ReportFile+TEXT(".ready");
        Player.OpenPage(EParityPage::Save);
        Player.SelectSlot(1);
        Player.Confirm();
        Report->SetBoolField(TEXT("save_returned_before_runner_termination"),true);
        Report->SetBoolField(TEXT("loaded_old_slot_before_interruption"),SameSnapshotKeyState(Before,State->GetSnapshot()));
        Report->SetStringField(TEXT("last_save_stage"),State->LastSaveWriterStage);
        Report->SetNumberField(TEXT("last_save_error"),State->LastSaveWriterError);
        WriteSaveWriterReport(ReportFile,Report,false);
        return;
    }

    if (Phase==TEXT("savewriterdenied"))
    {
        const bool Loaded=LoadAndSelectTitleSlot(Player,1);
        const FParitySnapshot SavedBefore=State->GetSnapshot();
        State->SetGameClock(4,600);
        const FParitySnapshot Requested=State->GetSnapshot();
        Player.OpenPage(EParityPage::Save);
        Player.SelectSlot(1);
        const bool SaveReturned= !Player.Confirm();
        const FParitySnapshot After=State->GetSnapshot();
        const bool Denied=Loaded && SaveReturned && State->LastSaveWriterStage==TEXT("atomic_commit_failed") &&
            State->LastSaveWriterError!=0 && SameSnapshotKeyState(Requested,After) && Player.Page==EParityPage::Save;
        AddStateFields(Report,TEXT("saved_before_attempt"),SavedBefore);
        AddStateFields(Report,TEXT("requested_state"),Requested);
        AddStateFields(Report,TEXT("live_after_failed_save"),After);
        Report->SetBoolField(TEXT("loaded_existing_slot"),Loaded);
        Report->SetBoolField(TEXT("menu_save_failed_cleanly_under_destination_lock"),Denied);
        Report->SetNumberField(TEXT("win32_commit_error"),State->LastSaveWriterError);
        Report->SetStringField(TEXT("save_stage"),State->LastSaveWriterStage);
        WriteSaveWriterReport(ReportFile,Report,Denied);
        return;
    }

    if (Phase==TEXT("savewriterrecover"))
    {
        const bool LoadOld=LoadAndSelectTitleSlot(Player,1);
        const FParitySnapshot Old=State->GetSnapshot();
        const bool OldState=LoadOld && Old.Level==1 && Old.GameWeekday==0 && Old.GameMinuteOfDay==720;
        State->SetGameClock(3,900);
        const bool SaveNew=SaveThroughMenu(Player,1);
        const bool ReloadNew=LoadAndSelectTitleSlot(Player,1);
        const FParitySnapshot New=State->GetSnapshot();
        const bool NewState=ReloadNew && New.Level==1 && New.GameWeekday==3 && New.GameMinuteOfDay==900;
        const bool LoadOther=LoadAndSelectTitleSlot(Player,2);
        const FParitySnapshot Other=State->GetSnapshot();
        const bool OtherState=LoadOther && Other.Level==2 && Other.GameWeekday==2 && Other.GameMinuteOfDay==840;
        AddStateFields(Report,TEXT("recovered_slot1"),Old);
        AddStateFields(Report,TEXT("rewritten_slot1"),New);
        AddStateFields(Report,TEXT("independent_slot2"),Other);
        Report->SetBoolField(TEXT("old_slot1_loaded_after_fault"),OldState);
        Report->SetBoolField(TEXT("ordinary_menu_save_slot1_succeeded"),SaveNew);
        Report->SetBoolField(TEXT("fresh_title_load_restored_new_slot1"),NewState);
        Report->SetBoolField(TEXT("slot2_remained_distinct_and_loadable"),OtherState);
        WriteSaveWriterReport(ReportFile,Report,OldState && SaveNew && NewState && OtherState);
        return;
    }

    if (Phase==TEXT("savewriterconcurrenta") || Phase==TEXT("savewriterconcurrentb"))
    {
        const bool bWriterA=Phase==TEXT("savewriterconcurrenta");
        State->NewGame();
        SetSeedLocation(Player,*State);
        const TMap<FString,int32> Attributes=State->GetSnapshot().Attributes;
        const int32 Level=bWriterA ? 1 : 3;
        const int32 Weekday=bWriterA ? 1 : 5;
        const int32 Minute=bWriterA ? 360 : 1380;
        const bool bProgression=State->SetProgression(Level,Attributes);
        State->SetGameClock(Weekday,Minute);
        State->SaveWriterTestReadyMarker=ReportFile+TEXT(".ready");
        State->SaveWriterTestWaitForCommitFile=FPaths::Combine(FPaths::GetPath(ReportFile),TEXT("concurrent.go"));
        const bool bSaved=bProgression && SaveThroughMenu(Player,1);
        const FParitySnapshot Result=State->GetSnapshot();
        const bool bExactState=Result.Level==Level && Result.GameWeekday==Weekday && Result.GameMinuteOfDay==Minute;
        AddStateFields(Report,bWriterA ? TEXT("writer_a") : TEXT("writer_b"),Result);
        Report->SetBoolField(TEXT("writer_saved_through_normal_menu"),bSaved);
        Report->SetBoolField(TEXT("writer_state_remained_coherent"),bExactState);
        Report->SetStringField(TEXT("save_stage"),State->LastSaveWriterStage);
        Report->SetNumberField(TEXT("win32_error"),State->LastSaveWriterError);
        WriteSaveWriterReport(ReportFile,Report,bSaved && bExactState && State->LastSaveWriterStage.StartsWith(TEXT("committed_")));
        return;
    }

    if (Phase==TEXT("savewriterverifyconcurrent"))
    {
        const bool bLoaded=LoadAndSelectTitleSlot(Player,1);
        const FParitySnapshot Result=State->GetSnapshot();
        const bool bWriterA=Result.Level==1 && Result.GameWeekday==1 && Result.GameMinuteOfDay==360;
        const bool bWriterB=Result.Level==3 && Result.GameWeekday==5 && Result.GameMinuteOfDay==1380;
        FParitySlotPreview Preview;
        const bool bPreview=State->ReadSlotPreview(1,Preview) && Preview.SchemaVersion==1 &&
            Preview.Level==Result.Level && Preview.LocationKey==Result.PlayerCell;
        AddStateFields(Report,TEXT("final_slot1"),Result);
        Report->SetBoolField(TEXT("load_succeeded_in_fresh_candidate_process"),bLoaded);
        Report->SetBoolField(TEXT("final_slot_is_exactly_one_complete_writer_state"),bWriterA || bWriterB);
        Report->SetStringField(TEXT("winning_writer"),bWriterA ? TEXT("A") : bWriterB ? TEXT("B") : TEXT("neither"));
        Report->SetBoolField(TEXT("preview_matches_complete_final_save"),bPreview);
        WriteSaveWriterReport(ReportFile,Report,bLoaded && (bWriterA || bWriterB) && bPreview);
        return;
    }

    if (Phase==TEXT("savewritercorrupt"))
    {
        const bool LoadOld=LoadAndSelectTitleSlot(Player,1);
        const FParitySnapshot Before=State->GetSnapshot();
        Player.OpenPage(EParityPage::TitleLoad);
        const bool Selected=Player.SelectSlot(2);
        const bool Confirmation=Selected && Player.Confirm() && Player.Page==EParityPage::TitleLoadConfirm;
        const bool FailedLoad=Confirmation && !Player.Confirm();
        const FParitySnapshot After=State->GetSnapshot();
        const bool FailedClosed=LoadOld && FailedLoad && Player.Page==EParityPage::TitleLoad &&
            SameSnapshotKeyState(Before,After) && State->LoadSlot(1) &&
            SameSnapshotKeyState(Before,State->GetSnapshot());
        AddStateFields(Report,TEXT("usable_slot1_before"),Before);
        AddStateFields(Report,TEXT("state_after_corrupt_slot2_rejected"),After);
        Report->SetBoolField(TEXT("corrupt_slot2_selected_in_title_menu"),Confirmation);
        Report->SetBoolField(TEXT("corrupt_slot2_rejected_without_state_mutation"),FailedClosed);
        WriteSaveWriterReport(ReportFile,Report,FailedClosed);
        return;
    }

    if (Phase==TEXT("savewriterverifydirect"))
    {
        const bool Slot1Rejected= !LoadAndSelectTitleSlot(Player,1);
        const bool LoadedSlot2=LoadAndSelectTitleSlot(Player,2);
        const FParitySnapshot Good=State->GetSnapshot();
        Player.OpenPage(EParityPage::TitleLoad);
        const bool Selected1=Player.SelectSlot(1);
        const bool Asked1=Selected1 && Player.Confirm() && Player.Page==EParityPage::TitleLoadConfirm;
        const bool RetryRejected=Asked1 && !Player.Confirm();
        const bool GoodPreserved=LoadedSlot2 && Good.Level==2 && Good.GameWeekday==2 && Good.GameMinuteOfDay==840 &&
            RetryRejected && SameSnapshotKeyState(Good,State->GetSnapshot());
        AddStateFields(Report,TEXT("slot2_survivor"),Good);
        Report->SetBoolField(TEXT("slot1_header_or_payload_rejected"),Slot1Rejected);
        Report->SetBoolField(TEXT("slot2_remains_a_loadable_usable_copy"),LoadedSlot2);
        Report->SetBoolField(TEXT("failed_slot1_load_did_not_replace_current_state"),GoodPreserved);
        WriteSaveWriterReport(ReportFile,Report,GoodPreserved);
        return;
    }

    WriteSaveWriterReport(ReportFile,Report,false);
}
