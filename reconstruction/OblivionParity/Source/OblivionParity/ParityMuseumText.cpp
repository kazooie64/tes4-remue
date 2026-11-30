#include "ParityState.h"

// Oblivion.esm SHA-256 a26e21ea8c3041f8737ffb3a266129dedb7f8a88590625ecfecd5eb7f66b4a70
// QUST 0004340C at offset 275252420, direct CNAM bytes; winning remaster record uses keys.
FString UParityState::MuseumJournalText(int32 Stage)
{
    switch (Stage)
    {
    case 10: return TEXT("Una Armina, the proprietor of the Museum of Oddities in Crucible, told me that she is always looking for new exhibits for her museum. If I find anything \"odd,\" I should bring it to her.");
    case 20: return TEXT("Una Armina was pleased with the \"blind\" Watcher's Eye that I brought for her museum. I should bring her any new Oddities that I find.");
    case 21: return TEXT("Una Armina paid me for the deformed Swamp Tentacle that I brought for her museum. I should bring her any new Oddities that I find.");
    case 22: return TEXT("Una Armina was pleased with the Sheogorath-shaped lump of amber that I brought for her museum. I should bring her any new Oddities that I find.");
    case 23: return TEXT("Una Armina was very happy with the Pelvis of Pelagius. I should bring her any new oddities I find.");
    case 24: return TEXT("Una Armina was happy to add Din's Ashes as an exhibit in her Museum of Oddities. I should bring her any new Oddities that I find.");
    case 25: return TEXT("I brought Una Armina a Two-Headed Septim I found, and she was happy to add it to her museum. I should bring her any new Oddities that I find.");
    case 26: return TEXT("Una Armina was pleased with the \"soul tomato\" I brought for her Museum of Oddities. I should bring her any new Oddities that I find.");
    case 27: return TEXT("Una Armina was pleased with the unusual Mixing Bowl I brought her. I should bring her any new Oddities that I find.");
    case 28: return TEXT("Una Armina was pleased with the Hound's Tooth Key I brought for her museum. I should bring her any new Oddities that I find.");
    case 29: return TEXT("Una Armina was happy to add my Dagger of Friendship as an exhibit in her Museum of Oddities. I should bring her any new Oddities that I find.");
    case 30: return TEXT("I brought Una Armina the Ring of Disrobing I found. She was pleased with it, and asked me to bring her any new Oddities I find.");
    case 31: return TEXT("Una Armina was pleased with the Mute Screaming Maw that I brought for her museum. I should bring her any new Oddities that I find.");
    case 50: return TEXT("I found a Blind Watcher's Eye. This might be something Una Armina would want for the Museum of Oddities.");
    case 51: return TEXT("I found a Deformed Swamp Tentacle. This might be something Una Armina would want for the Museum of Oddities.");
    case 52: return TEXT("I found a lump of Amber that looks vaguely like Sheogorath. This might be something Una Armina would want for the Museum of Oddities.");
    case 53: return TEXT("I've found an ancient pelvic bone with a small inscription that reads \"Pelagius III, 3rd Sun's Dawn.\" This might be something Una Armina would want for the Museum of Oddities.");
    case 54: return TEXT("I found the ashes of someone named Din in an urn deep in the ruins of Ebrocca. This might be something Una Armina would want for the Museum of Oddities.");
    case 55: return TEXT("I've found an unusual two-headed septim coin. This might be something Una Armina would want for the Museum of Oddities.");
    case 56: return TEXT("I've found a tomato which seems to act as a soul gem. This might be something Una Armina would want for the Museum of Oddities.");
    case 57: return TEXT("I've found an unusual alchemical Mixing Bowl. This might be something Una Armina would want for the Museum of Oddities.");
    case 58: return TEXT("I've found an unusual key made out of a Hound's Tooth. This might be something Una Armina would want for the Museum of Oddities.");
    case 59: return TEXT("I've found a Dagger of Friendship, which seems to heal anyone it strikes. This might be something Una Armina would want for the Museum of Oddities.");
    case 60: return TEXT("I've found a Ring of Disrobing. which forces anyone wearing it to remove all their clothes. This might be something Una Armina would want for the Museum of Oddities.");
    case 61: return TEXT("I've found a Mute Screaming Maw, which seems like something Una Armina might want to display at her Museum of Oddities.");
    case 190: return TEXT("Una Armina is dead. There's no point in looking for any more exhibits for her Museum of Oddities.");
    case 200: return TEXT("I've found all the interesting items for which Una Armina was searching.");
    default: return FString();
    }
}
