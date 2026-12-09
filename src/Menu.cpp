// Hush Money - pay off the witness before they tell the guards, in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
//
// SKSE Menu Framework: "Hush Money" with two pages.
//   Witnesses - everyone waiting to be paid right now: the crime, their price, the bounty they'd report, seconds left
//   Settings  - the time to pay, the price, the crimes covered, the glow, the messages; saved to HushMoney.ini
#include "Menu.h"
#include "Config.h"
#include "Hush.h"

#define _SILENCE_CXX17_CODECVT_HEADER_DEPRECATION_WARNING
#include "SKSEMenuFramework.h"

namespace Menu
{
	namespace
	{
		namespace UI = ImGuiMCP;

		void Hint(const char* a_text)
		{
			UI::TextDisabled("%s", a_text);
			UI::Spacing();
		}

		void __stdcall WitnessesPage()
		{
			const auto st = Hush::Snapshot();
			if (!st.ready) {
				Hint("Load a game to see who's watching.");
				return;
			}
			if (st.witnesses.empty()) {
				UI::Text("Nobody is waiting to be paid.");
				Hint("When someone sees you steal, pick a pocket or trespass, they glow gold and wait a few seconds before "
					 "telling the guards. Talk to them in time and pay them off.");
				return;
			}
			if (UI::BeginTable("witnesses", 5, UI::ImGuiTableFlags_RowBg | UI::ImGuiTableFlags_Borders | UI::ImGuiTableFlags_SizingStretchProp)) {
				UI::TableSetupColumn("Witness");
				UI::TableSetupColumn("Saw you");
				UI::TableSetupColumn("Price");
				UI::TableSetupColumn("Bounty");
				UI::TableSetupColumn("Tells the guards");
				UI::TableHeadersRow();
				for (const auto& w : st.witnesses) {
					UI::TableNextRow();
					UI::TableNextColumn();
					UI::Text("%s", w.name.c_str());
					UI::TableNextColumn();
					UI::Text("%s", w.crime.c_str());
					UI::TableNextColumn();
					UI::Text("%d gold", w.price);
					UI::TableNextColumn();
					UI::Text("%d gold", w.bounty);
					UI::TableNextColumn();
					if (w.talking) {
						UI::Text("talking to you");
					} else {
						UI::Text("in %.0f s", std::ceil(w.secondsLeft));
					}
				}
				UI::EndTable();
			}
			Hint("Several witnesses to one crime: pay any one of them and they all keep quiet. Talking to any of them stops all "
				 "their clocks; otherwise the first to run out tells the guards.");
		}

		void __stdcall SettingsPage()
		{
			auto& v = Config::Edit();
			bool  c = false;

			UI::SeparatorText("Hush money");
			c |= UI::SliderInt("Seconds to pay", &v.windowSeconds, 5, 60);
			Hint("How long a witness waits before telling the guards. Talking to them stops the clock; walking away "
				 "without paying starts it again.");
			c |= UI::SliderInt("Price: % of the bounty", &v.pricePercent, 0, 1000);
			c |= UI::SliderInt("Price: at least (gold)", &v.minimumPrice, 0, 1000);
			Hint("200% asks twice the bounty they'd report.");

			UI::SeparatorText("Crimes they can be paid to forget");
			c |= UI::Checkbox("Stealing", &v.steal);
			c |= UI::Checkbox("Pickpocketing", &v.pickpocket);
			c |= UI::Checkbox("Trespassing", &v.trespass);
			Hint("Only bystanders take bribes. Seen by the owner of what you took or by a guard nearby, switched off, or violent "
				 "(assault, murder): reported at once, as in the game.");

			UI::SeparatorText("Paying a fine");
			c |= UI::Checkbox("Pay instead of being arrested (theft only)", &v.payInsteadOfArrest);
			Hint("A guard stopping you over a bounty that's only for theft, pickpocketing or trespassing (nothing violent) "
				 "takes the bounty from your purse with the stolen goods, and you go free. Not enough gold, or a violent "
				 "bounty: the game's arrest as usual.");
			c |= UI::Checkbox("Pay and walk free (no jail)", &v.noJailOnPayFine);
			Hint("Paying a guard takes the gold and your stolen goods, then lets you go where you stand instead of moving "
				 "you to the jail. Choosing jail (or not being able to pay) still sends you there.");

			UI::SeparatorText("Witnesses");
			c |= UI::Checkbox("Gold glow on everyone who saw you", &v.glow);

			UI::SeparatorText("Messages");
			c |= UI::Checkbox("\"Ysolda saw you steal! Pay her off within 15 seconds...\"", &v.msgSeen);
			c |= UI::Checkbox("\"Ysolda is about to tell the guards!\"", &v.msgWarning);
			c |= UI::Checkbox("\"Ysolda takes the 50 gold. She saw nothing.\"", &v.msgPaid);
			c |= UI::Checkbox("\"Ysolda told the guards. Bounty: 25 gold.\"", &v.msgReported);

			if (c) {
				Config::Save();
			}
			UI::Spacing();
			Hint("Saved to HushMoney.ini as you change them.");
		}
	}

	void Register()
	{
		if (!SKSEMenuFramework::IsInstalled()) {
			spdlog::info("SKSE Menu Framework not installed: settings are in HushMoney.ini");
			return;
		}
		SKSEMenuFramework::SetSection("Hush Money");
		SKSEMenuFramework::AddSectionItem("Witnesses", WitnessesPage);
		SKSEMenuFramework::AddSectionItem("Settings", SettingsPage);
		spdlog::info("Pages added to SKSE Menu Framework");
	}
}
