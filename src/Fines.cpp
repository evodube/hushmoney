// Hush Money - pay off the witness before they tell the guards, in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
//
// Pay your fine and walk free: no trip to the jail.
//
// Paying a guard runs Faction.PlayerPayCrimeGold(abRemoveStolenItems, abGoToJail) from the guard's dialogue: the gold
// goes, the stolen goods go to the evidence chest, and with abGoToJail the player is moved to the jail. Hush Money
// binds its own PlayerPayCrimeGold over the game's: the same payment, with abGoToJail off while [Fines]
// NoJailOnPayFine is on. Going to jail when you choose it (or can't pay) is Faction.SendPlayerToJail, which is left
// alone.
#include "Fines.h"
#include "Config.h"

namespace Fines
{
	namespace
	{
		void PlayerPayCrimeGold(RE::TESFaction* a_faction, bool a_removeStolenItems, bool a_goToJail)
		{
			if (!a_faction) {
				return;
			}
			const bool stay = Config::Get().noJailOnPayFine;
			spdlog::info("Fine paid to {:08X}{}: stolen goods {}, {}", a_faction->GetFormID(),
				a_faction->GetName() && *a_faction->GetName() ? fmt::format(" ({})", a_faction->GetName()) : std::string(),
				a_removeStolenItems ? "taken" : "kept", a_goToJail && stay ? "let go where you stand (no jail)" : a_goToJail ? "to the jail" : "no jail");
			a_faction->PlayerPayCrimeGold(a_removeStolenItems, a_goToJail && !stay);
		}
	}

	bool Register(RE::BSScript::IVirtualMachine* a_vm)
	{
		if (!a_vm) {
			return false;
		}
		a_vm->RegisterFunction("PlayerPayCrimeGold"sv, "Faction"sv, PlayerPayCrimeGold);
		spdlog::info("Bound Faction.PlayerPayCrimeGold (pay your fine and walk free)");
		return true;
	}
}
