// Hush Money - pay off the witness before they tell the guards, in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

namespace Hush
{
	void Install();       // the co-save and the frame hook (at load)
	void OnDataLoaded();  // our forms, the dialogue event
	void OnGameLoaded();  // after a save loads or a new game starts

	struct WitnessRow
	{
		std::string name;
		std::string crime;  // "steal", ...
		int         price = 0;
		int         bounty = 0;
		float       secondsLeft = 0.0f;
		bool        talking = false;
	};
	struct Status
	{
		bool                    ready = false;  // HushMoney.esp found and a game loaded
		std::vector<WitnessRow> witnesses;      // everyone waiting to be paid
	};
	Status Snapshot();
}
