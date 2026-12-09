// Hush Money - pay off the witness before they tell the guards, in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
//
// Settings: Data\SKSE\Plugins\HushMoney.ini, changed live from the SKSE Menu Framework page and saved as they change.
#pragma once

namespace Config
{
	struct Settings
	{
		// [Hush]
		int  windowSeconds = 15;  // how long a witness waits before telling the guards (talking to them stops the clock)
		int  pricePercent = 200;  // the hush price: this % of the bounty they'd report...
		int  minimumPrice = 25;   // ...and never less than this
		// [Crimes] the crimes a witness can be paid to forget
		bool steal = true;
		bool pickpocket = true;
		bool trespass = true;
		// [Fines]
		bool noJailOnPayFine = true;  // paying a guard: pay, lose the stolen goods, and go free where you stand
		bool payInsteadOfArrest = true;  // a guard stopping you over theft only (no violent bounty): you pay, no arrest
		// [Witnesses]
		bool glow = true;  // a gold glow on everyone waiting to be paid
		// [Messages]
		bool msgSeen = true;      // "Ysolda saw you steal! Pay her off within 15 seconds before she tells the guards."
		bool msgWarning = true;   // "Ysolda is about to tell the guards!" (5 seconds left)
		bool msgPaid = true;      // "Ysolda takes the 50 gold. She saw nothing."
		bool msgReported = true;  // "Ysolda told the guards. Bounty: 25 gold."
	};

	void            Load();
	void            Save();
	const Settings& Get();
	Settings&       Edit();  // (then Save)
}
