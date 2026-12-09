// Hush Money - pay off the witness before they tell the guards, in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "Config.h"

namespace Config
{
	namespace
	{
		Settings    g_s;
		std::mutex  g_mtx;
		const char* kPath = "Data\\SKSE\\Plugins\\HushMoney.ini";

		int  ReadInt(const char* a_sec, const char* a_key, int a_def) { return ::GetPrivateProfileIntA(a_sec, a_key, a_def, kPath); }
		bool ReadBool(const char* a_sec, const char* a_key, bool a_def) { return ReadInt(a_sec, a_key, a_def ? 1 : 0) != 0; }
		void Write(const char* a_sec, const char* a_key, const std::string& a_val) { ::WritePrivateProfileStringA(a_sec, a_key, a_val.c_str(), kPath); }
		void WriteBool(const char* a_sec, const char* a_key, bool a_val) { Write(a_sec, a_key, a_val ? "1" : "0"); }
	}

	void Load()
	{
		std::lock_guard lk(g_mtx);
		const Settings  d;
		g_s.windowSeconds = std::clamp(ReadInt("Hush", "WindowSeconds", d.windowSeconds), 5, 60);
		g_s.pricePercent = std::clamp(ReadInt("Hush", "PricePercent", d.pricePercent), 0, 1000);
		g_s.minimumPrice = std::clamp(ReadInt("Hush", "MinimumPrice", d.minimumPrice), 0, 10000);
		g_s.steal = ReadBool("Crimes", "Steal", d.steal);
		g_s.pickpocket = ReadBool("Crimes", "Pickpocket", d.pickpocket);
		g_s.trespass = ReadBool("Crimes", "Trespass", d.trespass);
		g_s.noJailOnPayFine = ReadBool("Fines", "NoJailOnPayFine", d.noJailOnPayFine);
		g_s.payInsteadOfArrest = ReadBool("Fines", "PayInsteadOfArrest", d.payInsteadOfArrest);
		g_s.glow = ReadBool("Witnesses", "Glow", d.glow);
		g_s.msgSeen = ReadBool("Messages", "Seen", d.msgSeen);
		g_s.msgWarning = ReadBool("Messages", "Warning", d.msgWarning);
		g_s.msgPaid = ReadBool("Messages", "Paid", d.msgPaid);
		g_s.msgReported = ReadBool("Messages", "Reported", d.msgReported);
		spdlog::info("Settings: {} s to pay, price {}% of the bounty (at least {} gold); steal {}, pickpocket {}, trespass {}; glow {}; no jail on paying a fine {}, pay instead of arrest {}",
			g_s.windowSeconds, g_s.pricePercent, g_s.minimumPrice, g_s.steal, g_s.pickpocket, g_s.trespass, g_s.glow, g_s.noJailOnPayFine, g_s.payInsteadOfArrest);
	}

	void Save()
	{
		std::lock_guard lk(g_mtx);
		Write("Hush", "WindowSeconds", std::to_string(g_s.windowSeconds));
		Write("Hush", "PricePercent", std::to_string(g_s.pricePercent));
		Write("Hush", "MinimumPrice", std::to_string(g_s.minimumPrice));
		WriteBool("Crimes", "Steal", g_s.steal);
		WriteBool("Crimes", "Pickpocket", g_s.pickpocket);
		WriteBool("Crimes", "Trespass", g_s.trespass);
		WriteBool("Fines", "NoJailOnPayFine", g_s.noJailOnPayFine);
		WriteBool("Fines", "PayInsteadOfArrest", g_s.payInsteadOfArrest);
		WriteBool("Witnesses", "Glow", g_s.glow);
		WriteBool("Messages", "Seen", g_s.msgSeen);
		WriteBool("Messages", "Warning", g_s.msgWarning);
		WriteBool("Messages", "Paid", g_s.msgPaid);
		WriteBool("Messages", "Reported", g_s.msgReported);
	}

	const Settings& Get() { return g_s; }
	Settings&       Edit() { return g_s; }
}
