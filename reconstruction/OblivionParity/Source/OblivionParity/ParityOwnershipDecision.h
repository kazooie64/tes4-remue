#pragma once

#include <string>

namespace ParityOwnership
{
enum class OwnerSource { None, Reference, Cell };
enum class Prompt { Take, Steal, Unresolved };

struct Decision
{
    std::string EffectiveOwner;
    OwnerSource Source = OwnerSource::None;
    Prompt PromptAction = Prompt::Unresolved;
};

inline std::string CanonicalFormKey(std::string Key)
{
    const std::string::size_type Colon = Key.find(':');
    if (Colon == std::string::npos)
        return Key;
    std::string Digits = Key.substr(Colon + 1);
    bool Hex = !Digits.empty();
    for (char& C : Digits)
    {
        if (C >= 'a' && C <= 'f')
            C = static_cast<char>(C - 'a' + 'A');
        else if (!((C >= '0' && C <= '9') || (C >= 'A' && C <= 'F')))
            Hex = false;
    }
    if (Hex && Digits.size() == 8 && Digits[0] == '0' && Digits[1] == '0')
        Digits.erase(0, 2);
    return Key.substr(0, Colon + 1) + Digits;
}

// Manifest absence is unresolved unless both owner/type pairs were surveyed.
// Preserve a nonempty reference owner even when its type is unknown; it stays unresolved.
inline bool CanResolveManifestOwnership(bool HasReferenceOwner, bool HasReferenceType,
                                        bool HasCellOwner, bool HasCellType,
                                        const std::string& ReferenceOwner, const std::string& ReferenceType,
                                        const std::string& CellOwner, const std::string& CellType)
{
    if (HasReferenceOwner && !ReferenceOwner.empty()) return true;
    if (HasCellOwner && HasCellType && !CellOwner.empty() && !CellType.empty()) return true;
    return HasReferenceOwner && HasReferenceType && HasCellOwner && HasCellType &&
        ReferenceOwner.empty() && ReferenceType.empty() && CellOwner.empty() && CellType.empty();
}

inline Decision Resolve(const std::string& ReferenceOwner,
                        const std::string& ReferenceOwnerType,
                        const std::string& CellOwner,
                        const std::string& CellOwnerType,
                        const std::string& PlayerOwner = "Oblivion.esm:000007")
{
    Decision Result;
    std::string EffectiveType;
    const std::string CanonicalReferenceOwner = CanonicalFormKey(ReferenceOwner);
    const std::string CanonicalCellOwner = CanonicalFormKey(CellOwner);
    const std::string CanonicalPlayerOwner = CanonicalFormKey(PlayerOwner);
    if (!CanonicalReferenceOwner.empty())
    {
        Result.EffectiveOwner = CanonicalReferenceOwner;
        Result.Source = OwnerSource::Reference;
        EffectiveType = ReferenceOwnerType;
    }
    else if (!CanonicalCellOwner.empty())
    {
        Result.EffectiveOwner = CanonicalCellOwner;
        Result.Source = OwnerSource::Cell;
        EffectiveType = CellOwnerType;
    }

    if (Result.EffectiveOwner.empty())
        Result.PromptAction = Prompt::Take;
    else if (Result.EffectiveOwner == CanonicalPlayerOwner)
        Result.PromptAction = Prompt::Unresolved;
    else if (EffectiveType == "NPC_")
        Result.PromptAction = Prompt::Steal;
    else
        Result.PromptAction = Prompt::Unresolved;
    return Result;
}
}
