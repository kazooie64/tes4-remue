#include "AloysPackageModel.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
bool CompareCondition(double Value, const FString& Op, double Threshold)
{
    if (Op == TEXT("==")) return Value == Threshold;
    if (Op == TEXT("!=")) return Value != Threshold;
    if (Op == TEXT(">")) return Value > Threshold;
    if (Op == TEXT(">=")) return Value >= Threshold;
    if (Op == TEXT("<")) return Value < Threshold;
    if (Op == TEXT("<=")) return Value <= Threshold;
    return false;
}

bool ScheduleActive(const TSharedPtr<FJsonObject>& Schedule, int32 MinuteOfDay, int32 Weekday)
{
    if (!Schedule.IsValid() || MinuteOfDay < 0 || MinuteOfDay >= 1440 || Weekday < 0 || Weekday > 6) return false;
    const int32 PackageWeekday = int32(Schedule->GetNumberField(TEXT("weekday")));
    const int32 Month = int32(Schedule->GetNumberField(TEXT("month")));
    const int32 MonthDay = int32(Schedule->GetNumberField(TEXT("monthday")));
    const int32 StartHour = int32(Schedule->GetNumberField(TEXT("start_hour")));
    const int32 DurationHours = int32(Schedule->GetNumberField(TEXT("duration_hours")));
    if ((PackageWeekday >= 0 && PackageWeekday != Weekday) || Month >= 0 || MonthDay != 0) return false;
    if (StartHour < 0) return StartHour == -1;
    if (StartHour > 23 || DurationHours <= 0 || DurationHours > 24) return false;
    const int32 Offset = (MinuteOfDay - StartHour * 60 + 1440) % 1440;
    return Offset < DurationHours * 60;
}

bool ReadString(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, FString& Out)
{
    return Object.IsValid() && Object->TryGetStringField(Key, Out);
}

bool PluginIsSourcePinned(const TSharedPtr<FJsonObject>& Root, const FString& Plugin, const FString& ExpectedHash)
{
    const TSharedPtr<FJsonObject>* Source = nullptr;
    if (!Root->TryGetObjectField(TEXT("source"), Source) || !Source || !Source->IsValid()) return false;
    const TSharedPtr<FJsonObject>* Hashes = nullptr;
    if (!(*Source)->TryGetObjectField(TEXT("source_plugin_sha256"), Hashes) || !Hashes || !Hashes->IsValid()) return false;
    FString PinnedHash;
    return (*Hashes)->TryGetStringField(Plugin, PinnedHash) && PinnedHash == ExpectedHash;
}
}

bool FAloysPackageModel::Load(const FString& Path, TSharedPtr<FJsonObject>& OutRoot, FString& OutError)
{
    FString Json;
    if (!FFileHelper::LoadFileToString(Json, *Path)) { OutError = TEXT("package_source_unreadable"); return false; }
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), OutRoot) || !OutRoot.IsValid())
    { OutError = TEXT("package_source_invalid_json"); return false; }
    return ValidateSource(OutRoot, OutError);
}

bool FAloysPackageModel::ValidateSource(const TSharedPtr<FJsonObject>& Root, FString& OutError)
{
    if (!Root.IsValid() || int32(Root->GetNumberField(TEXT("schema"))) != 2)
    { OutError = TEXT("package_source_schema_mismatch"); return false; }
    const TSharedPtr<FJsonObject>* SourcePtr = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Packages = nullptr;
    if (!Root->TryGetObjectField(TEXT("source"), SourcePtr) || !SourcePtr || !SourcePtr->IsValid() ||
        !Root->TryGetArrayField(TEXT("packages"), Packages) || !Packages || Packages->IsEmpty())
    { OutError = TEXT("package_source_fields_missing"); return false; }
    const TSharedPtr<FJsonObject> Source = *SourcePtr;
    const TSharedPtr<FJsonObject>* Actor = nullptr;
    const TSharedPtr<FJsonObject>* Base = nullptr;
    if (!Source->TryGetObjectField(TEXT("placed_actor"), Actor) || !Actor || !Actor->IsValid() ||
        !Source->TryGetObjectField(TEXT("npc_base"), Base) || !Base || !Base->IsValid())
    { OutError = TEXT("placed_actor_or_base_missing"); return false; }
    if ((*Actor)->GetStringField(TEXT("ref")) != TEXT("Oblivion.esm:031868") ||
        (*Actor)->GetStringField(TEXT("base")) != TEXT("Oblivion.esm:031867") ||
        (*Base)->GetStringField(TEXT("plugin")) != TEXT("AltarESPMain.esp"))
    { OutError = TEXT("placed_actor_identity_mismatch"); return false; }

    const TSharedPtr<FJsonObject>* OverridesPtr = nullptr;
    if (!Root->TryGetObjectField(TEXT("override_audit"), OverridesPtr) || !OverridesPtr || !OverridesPtr->IsValid())
    { OutError = TEXT("override_audit_missing"); return false; }
    const TSharedPtr<FJsonObject> Overrides = *OverridesPtr;
    int32 PreviousLink = MIN_int32;
    for (const TSharedPtr<FJsonValue>& Value : *Packages)
    {
        const TSharedPtr<FJsonObject> Package = Value.IsValid() ? Value->AsObject() : nullptr;
        if (!Package.IsValid()) { OutError = TEXT("package_row_invalid"); return false; }
        FString Form, Plugin, PluginHash;
        if (!ReadString(Package, TEXT("form"), Form) || !ReadString(Package, TEXT("plugin"), Plugin) ||
            !ReadString(Package, TEXT("plugin_sha256"), PluginHash) || !PluginIsSourcePinned(Root, Plugin, PluginHash))
        { OutError = TEXT("package_plugin_hash_mismatch"); return false; }
        const int32 Link = int32(Package->GetNumberField(TEXT("link_ordinal")));
        if (Link <= PreviousLink) { OutError = TEXT("package_link_order_not_strict"); return false; }
        PreviousLink = Link;

        const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
        if (!Overrides->TryGetArrayField(Form, Rows) || !Rows || Rows->IsEmpty())
        { OutError = TEXT("winning_package_override_rows_invalid"); return false; }
        int32 WinnerOrder = MIN_int32;
        FString WinnerPlugin, WinnerHash;
        for (const TSharedPtr<FJsonValue>& RowValue : *Rows)
        {
            const TSharedPtr<FJsonObject> Row = RowValue.IsValid() ? RowValue->AsObject() : nullptr;
            if (!Row.IsValid()) continue;
            const int32 ListedOrder = int32(Row->GetNumberField(TEXT("plugin_listed_order")));
            if (ListedOrder > WinnerOrder)
            {
                WinnerOrder = ListedOrder;
                WinnerPlugin = Row->GetStringField(TEXT("plugin"));
                WinnerHash = Row->GetStringField(TEXT("plugin_sha256"));
            }
        }
        if (WinnerPlugin != Plugin || WinnerHash != PluginHash)
        { OutError = TEXT("package_is_not_listed_order_winner"); return false; }
    }
    return true;
}

TArray<bool> FAloysPackageModel::ScheduleActivity(const TSharedPtr<FJsonObject>& Root, int32 MinuteOfDay, int32 Weekday)
{
    TArray<bool> Activity;
    const TArray<TSharedPtr<FJsonValue>>* Packages = nullptr;
    if (!Root.IsValid() || !Root->TryGetArrayField(TEXT("packages"), Packages) || !Packages) return Activity;
    Activity.Reserve(Packages->Num());
    for (const TSharedPtr<FJsonValue>& Value : *Packages)
    {
        const TSharedPtr<FJsonObject> Package = Value.IsValid() ? Value->AsObject() : nullptr;
        const TSharedPtr<FJsonObject> Schedule = Package.IsValid() ? Package->GetObjectField(TEXT("schedule")) : nullptr;
        Activity.Add(ScheduleActive(Schedule, MinuteOfDay, Weekday));
    }
    return Activity;
}

FAloysModelResult FAloysPackageModel::Evaluate(const TSharedPtr<FJsonObject>& Root,
                                               const FAloysModelInput& Input)
{
    FAloysModelResult Result;
    if (!ValidateSource(Root, Result.Error)) return Result;
    if (Input.MinuteOfDay < 0 || Input.MinuteOfDay >= 1440 || Input.Weekday < 0 || Input.Weekday > 6 ||
        !FMath::IsFinite(Input.DistanceArgumentTES))
    { Result.Error = TEXT("invalid_model_input"); return Result; }
    const TArray<TSharedPtr<FJsonValue>>* Packages = nullptr;
    if (!Root->TryGetArrayField(TEXT("packages"), Packages) || !Packages)
    { Result.Error = TEXT("package_rows_missing"); return Result; }

    FRandomStream CandidateRandom(Input.CandidateRandomSeed);
    const bool bResolvedSameCell = !Input.ActorCellKey.IsEmpty() && !Input.SameCellReferenceCellKey.IsEmpty()
        ? Input.ActorCellKey == Input.SameCellReferenceCellKey
        : Input.bSameCell;
    int32 DrawIndex = 0;
    for (const TSharedPtr<FJsonValue>& Value : *Packages)
    {
        const TSharedPtr<FJsonObject> Package = Value.IsValid() ? Value->AsObject() : nullptr;
        if (!Package.IsValid()) continue;
        const FString PackageForm = Package->GetStringField(TEXT("form"));
        const int32 Link = int32(Package->GetNumberField(TEXT("link_ordinal")));
        if (Link < Input.FirstLinkOrdinal || Link > Input.LastLinkOrdinal) continue;
        if (!Input.IncludedForms.IsEmpty() && !Input.IncludedForms.Contains(PackageForm)) continue;
        const TSharedPtr<FJsonObject> Schedule = Package->GetObjectField(TEXT("schedule"));
        FAloysPackageDecision Decision;
        Decision.Form = PackageForm;
        Decision.Plugin = Package->GetStringField(TEXT("plugin"));
        Decision.LinkOrdinal = Link;
        Decision.Kind = Schedule->GetStringField(TEXT("kind_name"));
        Decision.bScheduleActive = ScheduleActive(Schedule, Input.MinuteOfDay, Input.Weekday);
        Decision.bConditionsPass = true;

        for (const TSharedPtr<FJsonValue>& ConditionValue : Package->GetArrayField(TEXT("conditions")))
        {
            const TSharedPtr<FJsonObject> Condition = ConditionValue.IsValid() ? ConditionValue->AsObject() : nullptr;
            if (!Condition.IsValid()) { Decision.bConditionsPass = false; continue; }
            const FString Function = Condition->GetStringField(TEXT("function"));
            const FString Op = Condition->GetStringField(TEXT("op"));
            FString ParamForm;
            Condition->TryGetStringField(TEXT("param1_form"), ParamForm);
            const double Threshold = Condition->GetNumberField(TEXT("threshold"));
            double Actual = 0.0;
            bool bSupported = true;
            if (Function == TEXT("GetStage")) Actual = Input.QuestStages.FindRef(ParamForm);
            else if (Function == TEXT("GetInSameCell"))
            {
                bSupported = ParamForm == TEXT("Oblivion.esm:031544");
                Actual = bResolvedSameCell ? 1.0 : 0.0;
            }
            else if (Function == TEXT("GetDistance"))
            {
                // 0x14 is unresolved in the stock caller; this is the explicit candidate argument.
                bSupported = ParamForm == TEXT("Oblivion.esm:000014");
                Actual = Input.DistanceArgumentTES;
            }
            else if (Function == TEXT("GetRandomPercent"))
            {
                if (Input.bRequireRecordedRandomDraws)
                {
                    if (!Input.RecordedRandomDraws.IsValidIndex(DrawIndex))
                    { Result.Error = TEXT("recorded_random_draw_missing"); return Result; }
                    Actual = Input.RecordedRandomDraws[DrawIndex++];
                }
                else Actual = CandidateRandom.RandRange(1, 100);
                if (Actual < 1.0 || Actual > 100.0 || Actual != FMath::FloorToDouble(Actual)) bSupported = false;
            }
            else bSupported = false;
            const bool bPass = bSupported && CompareCondition(Actual, Op, Threshold);
            Decision.bConditionsPass &= bPass;
            TSharedPtr<FJsonObject> ConditionResult = MakeShared<FJsonObject>();
            ConditionResult->SetNumberField(TEXT("ordinal"), Condition->GetNumberField(TEXT("ordinal")));
            ConditionResult->SetStringField(TEXT("function"), Function);
            ConditionResult->SetStringField(TEXT("param1_form"), ParamForm);
            if (Function == TEXT("GetInSameCell"))
            {
                ConditionResult->SetStringField(TEXT("actor_cell_key"), Input.ActorCellKey);
                ConditionResult->SetStringField(TEXT("same_cell_reference_cell_key"), Input.SameCellReferenceCellKey);
            }
            ConditionResult->SetStringField(TEXT("op"), Op);
            ConditionResult->SetNumberField(TEXT("actual"), Actual);
            ConditionResult->SetNumberField(TEXT("threshold"), Threshold);
            ConditionResult->SetBoolField(TEXT("supported"), bSupported);
            ConditionResult->SetBoolField(TEXT("passed"), bPass);
            Decision.ConditionResults.Add(MakeShared<FJsonValueObject>(ConditionResult));
            if (!bPass) break;
        }
        Decision.bEligible = Decision.bScheduleActive && Decision.bConditionsPass;
        Result.Decisions.Add(Decision);
        ++Result.EvaluatedCount;
        if (Decision.bEligible)
        {
            Result.SelectedForm = Decision.Form;
            Result.SelectedPlugin = Decision.Plugin;
            Result.SelectedKind = Decision.Kind;
            Result.bValid = true;
            Result.RandomDrawsConsumed = DrawIndex;
            return Result;
        }
    }
    Result.bValid = true;
    Result.RandomDrawsConsumed = DrawIndex;
    return Result;
}
