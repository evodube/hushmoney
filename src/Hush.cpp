// Hush Money - pay off the witness before they tell the guards, in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
//
// How it works:
//   - Every frame (the player's Update) it watches the player's non-violent bounty with every crime faction. When it
//     goes up, the rise is taken straight back off and held: the guards don't know yet.
//   - The game files each crime in its crime lists (ProcessLists::globalCrimes, one list per crime type) with everyone
//     who knows of it. A new steal / pickpocket / trespass crime of the same crime faction names the witnesses.
//       a guard nearby among them, the victim among them (the owner of what was taken never takes a bribe), or the
//       crime type switched off: the bounty goes back on at once, as the game had it; only bystanders can be paid
//       no crime turns up within half a second (a quest's bounty, say): the same
//       otherwise each witness waits, glowing gold, in HM_WitnessFaction (which shows their dialogue) for 15 seconds
//   - Talking to a witness stops the clock (every witness's, if several saw it). "Here's 50 gold..." hands them the gold (it's theirs now: pickpocket it
//     back if you dare); "I don't have that much" or "I'm not paying" sends them to the guards, as does running out
//     the clock. With several witnesses, paying any one of them keeps them all quiet; the first to report puts the
//     whole bounty on. Stealing again while they wait adds to the bounty and the price but never to the time: the
//     clock is the first theft's.
//   - The game's own reaction to the crime is kept off while it's hushed: a witness the player wrongs gets
//     "angry with the player", and a second crime then starts a fight; the crime also sends its witnesses and nearby
//     guards to react to it. Each frame, everyone reacting to a hushed crime (and every witness) has that undone, and
//     any fight they start with the player stopped, unless the player has since attacked someone of that hold
//     (a violent bounty: a real fight, left alone).
//   - A witness who dies takes it to the grave, as in the game (and the game's own "witness died" bounty removal is
//     kept off the rest of your bounty with that faction).
//   - Saved in the co-save, so a save made while a witness waits loads with them still waiting.
#include "Hush.h"
#include "Config.h"
#include "EspIds.h"

namespace Hush
{
	namespace
	{
		using CrimeType = RE::PackageNS::CRIME_TYPE;

		constexpr std::uint32_t kCosaveId = 'HUSH';
		constexpr std::uint32_t kRecReports = 'REPT';
		constexpr std::uint32_t kCosaveVersion = 1;

		constexpr float kMatchSeconds = 0.5f;       // how long a bounty rise waits for its crime to turn up
		constexpr float kCrimeSeconds = 1.0f;       // how long a new crime waits for its bounty rise
		constexpr float kDeathGuardSeconds = 3.0f;  // after a witness dies: the game's bounty removal is undone
		constexpr float kWarnAt = 5.0f;             // "about to tell the guards" with this many seconds left
		constexpr float kRecheckEvery = 1.0f;       // glow and faction upkeep
		constexpr float kGuardSightRange = 3000.0f; // outside, a guard further off than this didn't see it

		struct Witness
		{
			RE::ActorHandle handle;
			RE::FormID      formID = 0;
			std::string     name;          // (kept: an unloaded witness can't be asked)
			bool            female = false;
			float           left = 0.0f;
			bool            done = false;  // paid, or dead
			bool            talking = false;
			bool            warned = false;
		};

		// the game's reaction to the crime, taken off an actor while it's hushed
		struct Held
		{
			RE::ActorHandle handle;
			RE::Crime*      crime = nullptr;  // what they were reacting to (nullptr: nothing)
			bool            angry = false;    // they were angry with the player
		};

		struct Report
		{
			RE::TESFaction*         faction = nullptr;
			int                     bounty = 0;  // what they'd report
			CrimeType               type = CrimeType::kSteal;
			std::vector<Witness>    witnesses;
			std::vector<RE::Crime*> crimes;  // the game's crimes behind it (compared, never read: they may be gone)
			int                     violent = 0;  // the player's violent bounty with the faction when it was seen
			std::vector<Held>       held;         // the reactions kept off, given back if it's reported
			bool                    warned = false;  // "about to tell the guards" shown (once per crime, not per witness)
		};

		// crimes kept quiet a little while after they're paid for, so nobody picks them up again
		struct Quiet
		{
			RE::TESFaction*         faction;
			std::vector<RE::Crime*> crimes;
			int                     violent;
			float                   left;
		};
		constexpr float kQuietSeconds = 10.0f;

		struct Withheld  // a bounty rise taken back off, waiting for its crime
		{
			RE::TESFaction* faction;
			int             gold;
			float           age;
		};

		struct Silenced  // a witness who was paid: if they die later, the game would take their crime off your bounty
		{
			RE::ActorHandle handle;
			RE::TESFaction* faction;
		};

		struct NewCrime  // a crime that turned up in the game's lists, waiting for its bounty rise
		{
			RE::Crime* crime;
			CrimeType  type;
			float      age;
		};

		std::mutex g_mtx;

		// forms
		RE::TESFaction*      g_faction = nullptr;
		RE::TESGlobal*       g_price = nullptr;
		RE::TESEffectShader* g_glow = nullptr;
		RE::TESTopic*        g_topicPay = nullptr;
		RE::TESTopic*        g_topicBroke = nullptr;
		RE::TESTopic*        g_topicBounty = nullptr;
		RE::TESGlobal*       g_guardBounty = nullptr;
		RE::FormID           g_infoBounty = 0;
		RE::TESBoundObject*  g_gold = nullptr;
		RE::TESFaction*      g_guards = nullptr;  // IsGuardFaction: every hold guard is in it
		RE::FormID           g_infoPay[2]{};
		RE::FormID           g_infoReport[2]{};  // Broke, Refuse
		bool                 g_ready = false;

		// state
		std::vector<Report>                             g_reports;
		std::vector<Withheld>                           g_withheld;
		std::vector<NewCrime>                           g_newCrimes;
		std::vector<Silenced>                           g_silenced;
		std::vector<Quiet>                              g_quiet;
		std::unordered_set<RE::Crime*>                  g_seenCrimes;
		std::unordered_map<RE::TESFaction*, int>        g_lastBounty;  // non-violent, as it stood after last frame
		std::unordered_map<RE::TESFaction*, float>      g_deathGuard;
		bool                                            g_primed = false;  // the first frame after a load only looks
		bool                                            g_inGame = false;
		float                                           g_recheck = 0.0f;
		int                                             g_shownPrice = -1;
		int                                             g_shownBounty = -1;

		// ---------------------------------------------------------------- helpers
		// Debug.Notification (CommonLib's own isn't in this commit)
		void Notify(const std::string& a_text)
		{
			auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
			if (!vm) {
				return;
			}
			auto*                                                    args = RE::MakeFunctionArguments(RE::BSFixedString(a_text));
			RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
			vm->DispatchStaticCall("Debug", "Notification", args, cb);
		}

		std::string Name(RE::Actor* a)
		{
			const char* n = a ? a->GetDisplayFullName() : nullptr;
			return n && *n ? n : "Someone";
		}

		bool Female(RE::Actor* a)
		{
			auto* base = a ? a->GetActorBase() : nullptr;
			return base && base->GetSex() == RE::SEX::kFemale;
		}
		const char* Her(RE::Actor* a) { return Female(a) ? "her" : "him"; }
		const char* She(RE::Actor* a) { return Female(a) ? "she" : "he"; }
		const char* SheCap(RE::Actor* a) { return Female(a) ? "She" : "He"; }

		const char* Saw(CrimeType a_type)
		{
			switch (a_type) {
			case CrimeType::kPickpocket:
				return "caught you picking pockets";
			case CrimeType::kTrespass:
				return "caught you trespassing";
			default:
				return "saw you steal";
			}
		}

		const char* CrimeWord(CrimeType a_type)
		{
			switch (a_type) {
			case CrimeType::kPickpocket:
				return "pickpocket";
			case CrimeType::kTrespass:
				return "trespass";
			default:
				return "steal";
			}
		}

		bool Covered(CrimeType a_type)
		{
			const auto& c = Config::Get();
			switch (a_type) {
			case CrimeType::kSteal:
				return c.steal;
			case CrimeType::kPickpocket:
				return c.pickpocket;
			case CrimeType::kTrespass:
				return c.trespass;
			default:
				return false;
			}
		}

		int Price(const Report& a_r)
		{
			const auto& c = Config::Get();
			const int   p = static_cast<int>(std::lround(static_cast<double>(a_r.bounty) * c.pricePercent / 100.0));
			return (std::max)(p, c.minimumPrice);
		}

		int Bounty(RE::PlayerCharacter* a_player, RE::TESFaction* a_faction)
		{
			return static_cast<int>(a_player->GetNonViolentCrimeGoldValue(a_faction));
		}

		void SetBounty(RE::PlayerCharacter* a_player, RE::TESFaction* a_faction, int a_gold)
		{
			a_player->SetCrimeGoldValue(a_faction, false, static_cast<std::uint32_t>((std::max)(a_gold, 0)));
			g_lastBounty[a_faction] = Bounty(a_player, a_faction);
		}

		// the bounty goes on as the game would have had it
		void PutBack(RE::PlayerCharacter* a_player, RE::TESFaction* a_faction, int a_gold)
		{
			a_player->ModCrimeGoldValue(a_faction, false, a_gold);
			g_lastBounty[a_faction] = Bounty(a_player, a_faction);
		}

		// ---------------------------------------------------------------- the glow
		RE::ShaderReferenceEffect* FindGlow(RE::Actor* a)
		{
			RE::ShaderReferenceEffect* found = nullptr;
			auto*                      pl = RE::ProcessLists::GetSingleton();
			if (!pl || !g_glow || !a) {
				return nullptr;
			}
			const auto handle = a->GetHandle().native_handle();
			pl->ForEachShaderEffect([&](RE::ShaderReferenceEffect* e) {
				if (e && e->effectData == g_glow && !e->finished && e->target.native_handle() == handle) {
					found = e;
					return RE::BSContainer::ForEachResult::kStop;
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return found;
		}

		void Glow(RE::Actor* a, bool a_on)
		{
			if (!a || !g_glow) {
				return;
			}
			auto* e = FindGlow(a);
			if (a_on && !e && a->Is3DLoaded()) {
				a->ApplyEffectShader(g_glow, -1.0f);
			} else if (!a_on && e) {
				e->finished = true;
			}
		}

		// a witness stops waiting: out of the faction (no more dialogue) and no glow
		void Release(Witness& w)
		{
			w.done = true;
			w.talking = false;
			if (auto a = w.handle.get()) {
				a->RemoveFromFaction(g_faction);
				Glow(a.get(), false);
			}
		}

		void Wait(Witness& w)
		{
			if (auto a = w.handle.get()) {
				if (!a->IsInFaction(g_faction)) {
					a->AddToFaction(g_faction, 0);
				}
				Glow(a.get(), Config::Get().glow);
			}
		}

		// a witness tells the guards: the whole bounty goes on, and there's no one left to pay
		void Reported(RE::PlayerCharacter* a_player, Report& r, const Witness& a_who)
		{
			PutBack(a_player, r.faction, r.bounty);
			for (auto& w : r.witnesses) {
				if (!w.done) {
					Release(w);
				}
			}
			// the game's reaction comes back as it was held: whoever was reacting to the crime (the witnesses raising the
			// alarm, the guards coming for you) carries on, and whoever was angry with you is again; the one who told
			// the guards is angry with you whatever
			int resumed = 0;
			for (auto& held : r.held) {
				auto  ptr = held.handle.get();
				auto* a = ptr.get();
				if (!a || a->IsDead()) {
					continue;
				}
				auto& rd = a->GetActorRuntimeData();
				if (held.angry) {
					rd.boolFlags.set(RE::Actor::BOOL_FLAGS::kAngryWithPlayer);
				}
				auto* proc = rd.currentProcess;
				if (held.crime && g_seenCrimes.contains(held.crime) && proc && proc->high && !proc->high->crimeToReactTo) {
					proc->high->crimeToReactTo = held.crime;
					++resumed;
				}
				a->EvaluatePackage(false, false);
			}
			if (auto teller = a_who.handle.get(); teller && !teller->IsDead()) {
				teller->GetActorRuntimeData().boolFlags.set(RE::Actor::BOOL_FLAGS::kAngryWithPlayer);
				teller->EvaluatePackage(false, false);
			}
			spdlog::info("Gave the game back its reaction to the crime: {} reacting again, {} held", resumed, r.held.size());
			spdlog::info("{} ({:08X}) reported the crime: {} gold bounty with {:08X}", a_who.name, a_who.formID, r.bounty, r.faction->GetFormID());
			if (Config::Get().msgReported) {
				Notify(fmt::format("{} told the guards. Bounty: {} gold.", a_who.name, r.bounty));
			}
			r.bounty = 0;
		}

		Report* FindReport(RE::Actor* a, Witness** a_witness = nullptr)
		{
			if (!a) {
				return nullptr;
			}
			const auto h = a->GetHandle().native_handle();
			for (auto& r : g_reports) {
				for (auto& w : r.witnesses) {
					if (!w.done && w.handle.native_handle() == h) {
						if (a_witness) {
							*a_witness = &w;
						}
						return &r;
					}
				}
			}
			return nullptr;
		}

		// ---------------------------------------------------------------- each frame
		void ScanCrimes(float a_delta)
		{
			auto* pl = RE::ProcessLists::GetSingleton();
			if (!pl) {
				return;
			}
			std::unordered_set<RE::Crime*> now;
			for (const auto type : { CrimeType::kSteal, CrimeType::kPickpocket, CrimeType::kTrespass }) {
				auto* list = pl->globalCrimes[type];
				if (!list) {
					continue;
				}
				for (auto* c : *list) {
					if (!c) {
						continue;
					}
					now.insert(c);
					if (g_primed && !g_seenCrimes.contains(c)) {
						g_newCrimes.push_back({ c, type, 0.0f });
					}
				}
			}
			g_seenCrimes = std::move(now);
			for (auto& n : g_newCrimes) {
				n.age += a_delta;
				if (n.age > kCrimeSeconds && g_seenCrimes.contains(n.crime)) {
					// a crime no bounty rise came with: the game's own reaction (a crime faction-less owner warns, then fights)
					auto*       c = n.crime;
					std::size_t known = 0;
					{
						RE::BSReadLockGuard lk(c->lock);
						known = c->actorsKnowOfCrime.size();
					}
					// (only the crime faction and the owner are read: Crime::unk58 isn't always a form, and reading it crashed)
					spdlog::info("A {} crime with no bounty behind it (crime faction {:08X}, owner {:08X}, {} witness{}): left to the game",
						CrimeWord(n.type), c->crimeFaction ? c->crimeFaction->GetFormID() : 0, c->owner ? c->owner->GetFormID() : 0, known,
						known == 1 ? "" : "es");
				}
			}
			std::erase_if(g_newCrimes, [](const NewCrime& n) { return n.age > kCrimeSeconds || !g_seenCrimes.contains(n.crime); });
		}

		// A witness of a crime lies dead (waiting, or paid before): the game takes a crime off the bounty once its
		// witnesses are dead, and we'd already taken it off, so for a few seconds the faction's bounty doesn't drop.
		void GuardDeaths()
		{
			for (auto& r : g_reports) {
				for (auto& w : r.witnesses) {
					if (!w.done && r.bounty > 0) {
						auto ptr = w.handle.get();
						if (ptr && ptr->IsDead()) {
							g_deathGuard[r.faction] = kDeathGuardSeconds;
						}
					}
				}
			}
			std::erase_if(g_silenced, [](const Silenced& x) {
				auto ptr = x.handle.get();
				if (ptr && ptr->IsDead()) {
					g_deathGuard[x.faction] = kDeathGuardSeconds;
					return true;
				}
				return false;
			});
		}

		void WatchBounty(RE::PlayerCharacter* a_player, float a_delta)
		{
			for (auto it = g_deathGuard.begin(); it != g_deathGuard.end();) {
				it->second -= a_delta;
				it = it->second <= 0.0f ? g_deathGuard.erase(it) : std::next(it);
			}
			GuardDeaths();

			std::vector<RE::TESFaction*> factions;
			for (auto& entry : a_player->GetCrimeValue().crimeGoldMap) {
				factions.push_back(const_cast<RE::TESFaction*>(entry.first));
			}
			for (auto* f : factions) {
				if (!f) {
					continue;
				}
				const int  now = Bounty(a_player, f);
				const auto last = g_lastBounty.find(f);
				const int  before = last != g_lastBounty.end() ? last->second : 0;
				if (!g_primed) {
					g_lastBounty[f] = now;
				} else if (now > before) {
					spdlog::info("Bounty with {:08X} rose by {} (to {})", f->GetFormID(), now - before, now);
					// held back until we know who saw it
					g_withheld.push_back({ f, now - before, 0.0f });
					SetBounty(a_player, f, before);
				} else if (now < before && g_deathGuard.contains(f)) {
					// the game taking a dead witness's crime off a bounty we'd already taken it off
					spdlog::info("Kept {} gold of bounty with {:08X} the game took off for a dead witness", before - now, f->GetFormID());
					SetBounty(a_player, f, before);
				} else {
					g_lastBounty[f] = now;
				}
			}
		}

		void Seen(RE::PlayerCharacter* a_player, RE::TESFaction* a_faction, int a_gold, CrimeType a_type,
			std::vector<RE::Actor*>& a_witnesses, const std::vector<RE::Crime*>& a_crimes)
		{
			const float window = static_cast<float>(Config::Get().windowSeconds);
			// a crime already waiting in this hold: the new one goes on it (same clock, one payment for both)
			Report* r = nullptr;
			for (auto& x : g_reports) {
				if (x.faction == a_faction && x.bounty > 0) {
					r = &x;
					break;
				}
			}
			const bool more = r != nullptr;
			if (!r) {
				r = &g_reports.emplace_back();
				r->faction = a_faction;
				r->type = a_type;
				r->violent = static_cast<int>(a_player->GetViolentCrimeGoldValue(a_faction));
			}
			// A further theft while the first is waiting adds to the bounty and the price, but not to the time: the clock
			// is the first theft's (stealing again can't buy more time), and paying covers everything stolen so far.
			float left = window;
			for (const auto& w : r->witnesses) {
				if (!w.done) {
					left = (std::min)(left, w.left);
				}
			}
			r->bounty += a_gold;
			r->crimes.insert(r->crimes.end(), a_crimes.begin(), a_crimes.end());
			for (auto* a : a_witnesses) {
				Witness* w = nullptr;
				if (FindReport(a, &w) != r || !w) {
					w = &r->witnesses.emplace_back();
					w->handle = a->GetHandle();
					w->formID = a->GetFormID();
					w->name = Name(a);
					w->female = Female(a);
					w->left = left;  // (someone new seeing a further theft runs on the same clock)
				}
				Wait(*w);
			}
			const int price = Price(*r);
			spdlog::info("{} gold bounty with {:08X} held: {} witness{} ({}), {} gold to hush each", r->bounty, a_faction->GetFormID(),
				a_witnesses.size(), a_witnesses.size() == 1 ? "" : "es", Name(a_witnesses.front()), price);
			if (Config::Get().msgSeen) {
				auto* a = a_witnesses.front();
				if (more) {
					// (another theft on the same crime: no new message, the price in the dialogue says it)
				} else if (a_witnesses.size() == 1) {
					Notify(fmt::format("{} {}! Pay {} off within {} seconds before {} tells the guards.", Name(a), Saw(a_type), Her(a),
						Config::Get().windowSeconds, She(a)));
				} else {
					Notify(fmt::format("{} and {} other{} {}! Pay one of them off within {} seconds before they tell the guards.", Name(a),
						a_witnesses.size() - 1, a_witnesses.size() == 2 ? "" : "s", Saw(a_type), Config::Get().windowSeconds));
				}
			}
		}

		// The victim: the actor who owns what was taken (or is in the faction that owns it). A victim never takes a bribe.
		bool IsOwner(RE::Actor* a, RE::TESForm* a_owner)
		{
			if (!a || !a_owner) {
				return false;
			}
			if (auto* base = a->GetActorBase(); base && (base == a_owner || base->GetFormID() == a_owner->GetFormID())) {
				return true;
			}
			auto* fac = a_owner->As<RE::TESFaction>();
			return fac && a->IsInFaction(fac);
		}

		// A guard only counts if they could really have seen it: in the same interior as the player, or close by
		// outside. (The game lists guards elsewhere among those who "know" of a crime too.)
		bool GuardNearby(RE::PlayerCharacter* a_player, RE::Actor* a)
		{
			auto* here = a_player->GetParentCell();
			if (here && here->IsInteriorCell()) {
				return a->GetParentCell() == here;
			}
			return a->GetPosition().GetDistance(a_player->GetPosition()) < kGuardSightRange;
		}

		void Match(RE::PlayerCharacter* a_player, float a_delta)
		{
			for (auto it = g_withheld.begin(); it != g_withheld.end();) {
				it->age += a_delta;
				bool       guard = false, owner = false, found = false;
				std::string ownerName;
				CrimeType  type = CrimeType::kSteal;
				std::vector<RE::Actor*> witnesses;
				std::vector<RE::Crime*> crimes;
				for (auto n = g_newCrimes.begin(); n != g_newCrimes.end();) {
					auto* c = n->crime;
					if (c->crimeFaction != it->faction) {
						++n;
						continue;
					}
					std::vector<RE::Actor*> those;
					bool                    guardHere = false;
					{
						RE::BSReadLockGuard lk(c->lock);
						for (auto& h : c->actorsKnowOfCrime) {
							auto ptr = h.get();
							auto* a = ptr.get();
							if (!a || a == a_player || a->IsDead() || a->IsPlayerTeammate()) {
								continue;
							}
							if (g_guards && a->IsInFaction(g_guards)) {  // (Actor::IsGuard's flag is set on shopkeepers too)
								if (GuardNearby(a_player, a)) {
									if (!guardHere) {
										spdlog::info("Guard {} ({:08X}) saw the crime", Name(a), a->GetFormID());
									}
									guardHere = true;
								}
							} else if (IsOwner(a, c->owner)) {
								// the victim saw it: they don't take bribes
								if (!owner) {
									ownerName = Name(a);
								}
								owner = true;
							} else if (std::find(witnesses.begin(), witnesses.end(), a) == witnesses.end()) {
								those.push_back(a);
							}
						}
					}
					if (those.empty() && !guardHere && !owner) {
						++n;  // nobody on it yet: it may fill in a moment
						continue;
					}
					found = true;
					guard = guard || guardHere;
					type = n->type;
					witnesses.insert(witnesses.end(), those.begin(), those.end());
					crimes.push_back(c);
					n = g_newCrimes.erase(n);
				}

				if (found && (guard || owner || !Covered(type) || witnesses.empty())) {
					spdlog::info("{} gold bounty with {:08X} left to the game ({})", it->gold, it->faction->GetFormID(),
						guard                ? std::string("a guard saw it") :
						owner                ? fmt::format("{}, whose it was, saw it", ownerName) :
						!Covered(type)       ? fmt::format("{} is switched off", CrimeWord(type)) :
						                       std::string("no one to pay"));
					PutBack(a_player, it->faction, it->gold);
					it = g_withheld.erase(it);
				} else if (found) {
					Seen(a_player, it->faction, it->gold, type, witnesses, crimes);
					it = g_withheld.erase(it);
				} else if (it->age > kMatchSeconds) {
					spdlog::info("{} gold bounty with {:08X} left to the game (no witnessed crime turned up)", it->gold, it->faction->GetFormID());
					PutBack(a_player, it->faction, it->gold);
					it = g_withheld.erase(it);
				} else {
					++it;
				}
			}
		}

		// Undo the game's reaction to a hushed crime on one actor: no longer angry with the player, not reacting to
		// the crime, no alarm, and no fight with the player (unless the player has done something violent since).
		void Calm(RE::PlayerCharacter* a_player, RE::Actor* a, const std::vector<RE::Crime*>& a_crimes, bool a_fightOk,
			std::vector<Held>* a_record = nullptr)
		{
			if (!a || a == a_player || a->IsDead()) {
				return;
			}
			auto&      rd = a->GetActorRuntimeData();
			auto*      proc = rd.currentProcess;
			RE::Crime* reacting = proc && proc->high ? proc->high->crimeToReactTo : nullptr;
			const bool ours = reacting && std::find(a_crimes.begin(), a_crimes.end(), reacting) != a_crimes.end();
			const bool angry = rd.boolFlags.all(RE::Actor::BOOL_FLAGS::kAngryWithPlayer);
			if (a_record && (ours || angry)) {
				const auto h = a->GetHandle().native_handle();
				auto it = std::find_if(a_record->begin(), a_record->end(), [&](const Held& x) { return x.handle.native_handle() == h; });
				if (it == a_record->end()) {
					it = a_record->insert(a_record->end(), Held{ a->GetHandle() });
				}
				if (ours) {
					it->crime = reacting;
				}
				it->angry = it->angry || angry;
			}
			rd.boolFlags.reset(RE::Actor::BOOL_FLAGS::kAngryWithPlayer);
			if (ours) {
				proc->high->crimeToReactTo = nullptr;
				if (a->IsAlarmed()) {
					a->StopAlarmOnActor();
				}
			}
			if (!a_fightOk && a->IsInCombat()) {
				auto target = rd.currentCombatTarget.get();
				if (target.get() == a_player) {
					spdlog::info("Stopped {:08X} fighting over a hushed crime", a->GetFormID());
					a->StopCombat();
				}
			}
		}

		bool Reacting(RE::Actor* a, const std::vector<RE::Crime*>& a_crimes)
		{
			auto* proc = a ? a->GetActorRuntimeData().currentProcess : nullptr;
			auto* crime = proc && proc->high ? proc->high->crimeToReactTo : nullptr;
			return crime && std::find(a_crimes.begin(), a_crimes.end(), crime) != a_crimes.end();
		}

		// every frame: the witnesses of crimes being hushed (and just hushed), and anyone loaded reacting to one
		void KeepQuiet(RE::PlayerCharacter* a_player, float a_delta)
		{
			for (auto& q : g_quiet) {
				q.left -= a_delta;
			}
			std::erase_if(g_quiet, [](const Quiet& q) { return q.left <= 0.0f; });
			if (g_reports.empty() && g_quiet.empty()) {
				return;
			}
			auto fightOk = [&](RE::TESFaction* f, int violent) {
				return static_cast<int>(a_player->GetViolentCrimeGoldValue(f)) > violent;  // they attacked someone since
			};
			for (auto& r : g_reports) {
				const bool ok = fightOk(r.faction, r.violent);
				for (const auto& w : r.witnesses) {
					if (!w.done) {
						auto ptr = w.handle.get();
						Calm(a_player, ptr.get(), r.crimes, ok, &r.held);
					}
				}
			}
			auto* pl = RE::ProcessLists::GetSingleton();
			if (!pl) {
				return;
			}
			for (auto& h : pl->highActorHandles) {
				auto  ptr = h.get();
				auto* a = ptr.get();
				if (!a) {
					continue;
				}
				for (auto& r : g_reports) {
					if (Reacting(a, r.crimes)) {
						Calm(a_player, a, r.crimes, fightOk(r.faction, r.violent), &r.held);
					}
				}
				for (const auto& q : g_quiet) {
					if (Reacting(a, q.crimes)) {
						Calm(a_player, a, q.crimes, fightOk(q.faction, q.violent));
					}
				}
			}
		}

		void Tick(RE::PlayerCharacter* a_player, float a_delta)
		{
			auto*           ui = RE::UI::GetSingleton();
			auto*           topics = RE::MenuTopicManager::GetSingleton();
			const bool      inDialogue = ui && topics && ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME);
			const auto      speaker = inDialogue ? topics->speaker.native_handle() : 0;
			const bool      recheck = (g_recheck -= a_delta) <= 0.0f;
			if (recheck) {
				g_recheck = kRecheckEvery;
			}

			for (auto& r : g_reports) {
				// talking to any witness of the crime stops every clock on it (paying one keeps them all quiet)
				const bool talking = speaker && std::any_of(r.witnesses.begin(), r.witnesses.end(),
					[&](const Witness& w) { return !w.done && w.handle.native_handle() == speaker; });
				for (auto& w : r.witnesses) {
					if (w.done || r.bounty <= 0) {
						continue;
					}
					auto ptr = w.handle.get();
					auto* a = ptr.get();  // (none: unloaded, out of reach; the clock runs on)
					if (a && a->IsDead()) {
						spdlog::info("{} ({:08X}) died: the crime goes with them", w.name, w.formID);
						Release(w);
						g_deathGuard[r.faction] = kDeathGuardSeconds;
						continue;
					}
					w.talking = a && speaker == a->GetHandle().native_handle();
					if (talking) {
						continue;  // the clock stops while you talk
					}
					w.left -= a_delta;
					if (recheck) {
						Wait(w);  // (their 3D may have loaded again, or a save restored them)
					}
					if (!r.warned && w.left <= kWarnAt && w.left > 0.0f) {
						r.warned = true;  // one message for the crime, however many saw it
						if (Config::Get().msgWarning) {
							const auto waiting = std::count_if(r.witnesses.begin(), r.witnesses.end(), [](const Witness& x) { return !x.done; });
							Notify(waiting > 1 ? std::string("The witnesses are about to tell the guards!") :
							                     fmt::format("{} is about to tell the guards!", w.name));
						}
					}
					if (w.left <= 0.0f) {
						Reported(a_player, r, w);
						break;
					}
				}
			}
			// done with: every witness paid or dead (the bounty's gone for good), or reported
			std::erase_if(g_reports, [](const Report& r) {
				return r.bounty <= 0 || std::all_of(r.witnesses.begin(), r.witnesses.end(), [](const Witness& w) { return w.done; });
			});

			// anyone loaded still in the faction who isn't waiting any more (a save from before, say) leaves it
			if (recheck && g_faction) {
				if (auto* pl = RE::ProcessLists::GetSingleton()) {
					for (auto& h : pl->highActorHandles) {
						auto ptr = h.get();
						auto* a = ptr.get();
						if (a && a->IsInFaction(g_faction) && !FindReport(a)) {
							a->RemoveFromFaction(g_faction);
							Glow(a, false);
						}
					}
				}
			}
		}

		// the price of whoever you're looking at or talking to: in HM_Price (the dialogue's gold check) and the topics
		void ShowPrice()
		{
			RE::ObjectRefHandle focus;
			auto*               ui = RE::UI::GetSingleton();
			auto*               topics = RE::MenuTopicManager::GetSingleton();
			if (ui && topics && ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME)) {
				focus = topics->speaker;
			} else if (auto* pick = RE::CrosshairPickData::GetSingleton()) {
				focus = pick->GetActiveTarget();
			}
			auto  ref = focus.get();
			auto* a = ref ? ref->As<RE::Actor>() : nullptr;

			// a hold guard: what you owe their hold, for "I'd like to pay my bounty." (no bounty: kept out of reach)
			if (a && g_guards && a->IsInFaction(g_guards)) {
				auto*     player = RE::PlayerCharacter::GetSingleton();
				auto*     hold = a->GetCrimeFaction();
				const int owed = player && hold ? static_cast<int>(player->GetViolentCrimeGoldValue(hold) + player->GetNonViolentCrimeGoldValue(hold)) : 0;
				if (owed != g_shownBounty) {
					g_shownBounty = owed;
					g_guardBounty->value = owed > 0 ? static_cast<float>(owed) : 1.0e9f;
					if (owed > 0) {
						g_topicBounty->fullName = fmt::format("I'd like to pay my bounty. ({} gold)", owed).c_str();
					}
				}
			}

			auto* r = FindReport(a);
			if (!r) {
				return;
			}
			const int price = Price(*r);
			if (price == g_shownPrice) {
				return;
			}
			g_shownPrice = price;
			g_price->value = static_cast<float>(price);
			g_topicPay->fullName = fmt::format("Here's {} gold. You didn't see anything.", price).c_str();
			g_topicBroke->fullName = fmt::format("I don't have {} gold on me.", price).c_str();
		}

		// Theft is a fine, not an arrest. With a bounty in a hold that's only non-violent (theft, pickpocketing,
		// trespassing) and the gold for it, the bounty is paid (gold and stolen goods taken) the moment one of that
		// hold's guards close by notices the player, before they can start the arrest. If an arrest conversation opens
		// anyway (the player talking to a guard), it's paid then and the conversation closed. Leaving an arrest
		// conversation is resisting arrest to the game, so for a few seconds after a payment that hold's guards are
		// stopped from fighting the player and any bounty the game adds for it is taken off again.
		// Not enough gold, or anything violent: the game's arrest.
		struct AfterPay
		{
			RE::TESFaction* hold;
			float           left;
		};
		std::vector<AfterPay> g_afterPay;
		bool                  g_wasInDialogue = false;
		float                 g_noticeTimer = 0.0f;

		constexpr float kNoticeEvery = 0.25f;     // how often guards close by are checked
		constexpr float kNoticeRange = 1200.0f;   // close enough to come over and arrest
		constexpr float kAfterPaySeconds = 6.0f;  // resisting-arrest cleanup after a payment

		// the theft-only bounty with this hold the player can pay, or 0
		int PayableTheft(RE::PlayerCharacter* a_player, RE::TESFaction* a_hold, RE::Actor* a_guard, bool a_log)
		{
			const int theft = static_cast<int>(a_player->GetNonViolentCrimeGoldValue(a_hold));
			if (theft <= 0) {
				return 0;
			}
			if (const int violent = static_cast<int>(a_player->GetViolentCrimeGoldValue(a_hold)); violent > 0) {
				if (a_log) {
					spdlog::info("Guard {} and a violent bounty ({} gold) with {:08X}: the game's arrest", Name(a_guard), violent, a_hold->GetFormID());
				}
				return 0;
			}
			if (a_player->GetGoldAmount() < theft) {
				if (a_log) {
					spdlog::info("Guard {}: {} gold bounty with {:08X} but only {} gold in the purse: the game's arrest", Name(a_guard), theft,
						a_hold->GetFormID(), a_player->GetGoldAmount());
				}
				return 0;
			}
			return theft;
		}

		void PayTheft(RE::PlayerCharacter* a_player, RE::TESFaction* a_hold, RE::Actor* a_guard, int a_theft, const char* a_how)
		{
			spdlog::info("Guard {} ({}): paid the {} gold theft bounty with {:08X} instead of an arrest", Name(a_guard), a_how, a_theft,
				a_hold->GetFormID());
			a_hold->PlayerPayCrimeGold(true, false);
			g_lastBounty[a_hold] = 0;
			g_shownBounty = -1;
			g_afterPay.push_back({ a_hold, kAfterPaySeconds });
			Notify(fmt::format("A guard collected your {} gold bounty. Your stolen goods were taken.", a_theft));
		}

		void PayInsteadOfArrest(RE::PlayerCharacter* a_player, float a_delta)
		{
			// after a payment: no fight with that hold's guards, no bounty for "resisting"
			for (auto& ap : g_afterPay) {
				ap.left -= a_delta;
				const int violent = static_cast<int>(a_player->GetViolentCrimeGoldValue(ap.hold));
				const int other = static_cast<int>(a_player->GetNonViolentCrimeGoldValue(ap.hold));
				if (violent > 0 || other > 0) {
					spdlog::info("Took off {} + {} gold the game added with {:08X} for leaving the arrest", violent, other, ap.hold->GetFormID());
					a_player->SetCrimeGoldValue(ap.hold, true, 0);
					a_player->SetCrimeGoldValue(ap.hold, false, 0);
					g_lastBounty[ap.hold] = 0;
					std::erase_if(g_withheld, [&](const Withheld& w) { return w.faction == ap.hold; });
				}
				if (auto* pl = RE::ProcessLists::GetSingleton()) {
					for (auto& h : pl->highActorHandles) {
						auto  ptr = h.get();
						auto* a = ptr.get();
						if (!a || a->IsDead() || !g_guards || !a->IsInFaction(g_guards) || a->GetCrimeFaction() != ap.hold) {
							continue;
						}
						auto& rd = a->GetActorRuntimeData();
						rd.boolFlags.reset(RE::Actor::BOOL_FLAGS::kAngryWithPlayer);
						if (a->IsInCombat() && rd.currentCombatTarget.get().get() == a_player) {
							spdlog::info("Stopped guard {:08X} fighting over a paid bounty", a->GetFormID());
							a->StopCombat();
						}
						if (a->IsAlarmed()) {
							a->StopAlarmOnActor();
						}
					}
				}
			}
			std::erase_if(g_afterPay, [](const AfterPay& ap) { return ap.left <= 0.0f; });

			auto*      ui = RE::UI::GetSingleton();
			auto*      topics = RE::MenuTopicManager::GetSingleton();
			const bool inDialogue = ui && topics && ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME);
			const bool opened = inDialogue && !g_wasInDialogue;
			g_wasInDialogue = inDialogue;
			if (!Config::Get().payInsteadOfArrest || !g_guards) {
				return;
			}

			// an arrest conversation opened anyway: pay and close it
			if (opened) {
				auto  ref = topics->speaker.get();
				auto* guard = ref ? ref->As<RE::Actor>() : nullptr;
				auto* hold = guard && guard->IsInFaction(g_guards) ? guard->GetCrimeFaction() : nullptr;
				if (hold) {
					if (const int theft = PayableTheft(a_player, hold, guard, true); theft > 0) {
						PayTheft(a_player, hold, guard, theft, "in conversation");
						if (auto* q = RE::UIMessageQueue::GetSingleton()) {
							q->AddMessage(RE::DialogueMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide, nullptr);
						}
					}
				}
				return;
			}
			if (inDialogue || (g_noticeTimer -= a_delta) > 0.0f) {
				return;
			}
			g_noticeTimer = kNoticeEvery;

			// a guard close by notices the player: pay before they come over
			auto* pl = RE::ProcessLists::GetSingleton();
			if (!pl) {
				return;
			}
			const auto here = a_player->GetPosition();
			for (auto& h : pl->highActorHandles) {
				auto  ptr = h.get();
				auto* a = ptr.get();
				if (!a || a->IsDead() || !a->IsInFaction(g_guards) || a->GetPosition().GetDistance(here) > kNoticeRange) {
					continue;
				}
				auto* hold = a->GetCrimeFaction();
				if (!hold || a_player->GetNonViolentCrimeGoldValue(hold) <= 0 || a->RequestDetectionLevel(a_player) <= 0) {
					continue;
				}
				if (const int theft = PayableTheft(a_player, hold, a, false); theft > 0) {  // (no log: checked 4 times a second)
					PayTheft(a_player, hold, a, theft, "noticed you");
				}
				return;  // (one guard a check)
			}
		}

		void OnFrame(float a_delta)
		{
			if (!g_ready || !g_inGame) {
				return;
			}
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player || player->IsDead()) {
				return;
			}
			std::lock_guard lk(g_mtx);
			ScanCrimes(a_delta);
			WatchBounty(player, a_delta);
			g_primed = true;
			Match(player, a_delta);
			KeepQuiet(player, a_delta);
			Tick(player, a_delta);
			PayInsteadOfArrest(player, a_delta);
			ShowPrice();
		}

		struct PlayerUpdate
		{
			static void thunk(RE::PlayerCharacter* a_this, float a_delta)
			{
				func(a_this, a_delta);
				OnFrame(a_delta);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// ---------------------------------------------------------------- the dialogue
		void Pay(RE::FormID a_speaker)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* a = RE::TESForm::LookupByID<RE::Actor>(a_speaker);
			if (!player || !a) {
				return;
			}
			std::lock_guard lk(g_mtx);
			Witness*        w = nullptr;
			auto*           r = FindReport(a, &w);
			if (!r || !w) {
				return;
			}
			const int price = Price(*r);
			if (player->GetGoldAmount() < price) {
				Reported(player, *r, *w);
				return;
			}
			player->RemoveItem(g_gold, price, RE::ITEM_REMOVE_REASON::kRemove, nullptr, a);  // it's theirs now
			// one payment keeps them all quiet: whoever you paid sees to the others
			const auto others = std::count_if(r->witnesses.begin(), r->witnesses.end(), [](const Witness& x) { return !x.done; }) - 1;
			g_quiet.push_back({ r->faction, r->crimes, r->violent, kQuietSeconds });
			for (auto& x : r->witnesses) {
				if (x.done) {
					continue;
				}
				{
					auto ptr = x.handle.get();
					Calm(player, ptr.get(), r->crimes, false);
				}
				Release(x);
				if (g_silenced.size() >= 256) {
					g_silenced.erase(g_silenced.begin());
				}
				g_silenced.push_back({ x.handle, r->faction });
			}
			spdlog::info("Paid {} {} gold: {} gold bounty with {:08X} forgotten ({} other witness{})", Name(a), price, r->bounty,
				r->faction->GetFormID(), others, others == 1 ? "" : "es");
			if (Config::Get().msgPaid) {
				if (others > 0) {
					Notify(fmt::format("{} takes the {} gold. {} keep quiet about it.", Name(a), price, SheCap(a)));
				} else {
					Notify(fmt::format("{} takes the {} gold. {} saw nothing.", Name(a), price, SheCap(a)));
				}
			}
		}

		// "I'd like to pay my bounty." to a hold guard: the gold and the stolen goods go, and you walk free (unless
		// NoJailOnPayFine is off, when it's the game's trip to the jail)
		void PayBounty(RE::FormID a_speaker)
		{
			auto* a = RE::TESForm::LookupByID<RE::Actor>(a_speaker);
			auto* hold = a ? a->GetCrimeFaction() : nullptr;
			if (!hold) {
				return;
			}
			spdlog::info("Paying the bounty with {:08X} to {} ({:08X})", hold->GetFormID(), Name(a), a_speaker);
			hold->PlayerPayCrimeGold(true, !Config::Get().noJailOnPayFine);
			std::lock_guard lk(g_mtx);
			g_shownBounty = -1;
		}

		void Refused(RE::FormID a_speaker)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* a = RE::TESForm::LookupByID<RE::Actor>(a_speaker);
			if (!player || !a) {
				return;
			}
			std::lock_guard lk(g_mtx);
			Witness*        w = nullptr;
			if (auto* r = FindReport(a, &w); r && w) {
				Reported(player, *r, *w);
			}
		}

		class TopicSink : public RE::BSTEventSink<RE::TESTopicInfoEvent>
		{
		public:
			static TopicSink* Get()
			{
				static TopicSink s;
				return &s;
			}

			RE::BSEventNotifyControl ProcessEvent(const RE::TESTopicInfoEvent* a_event, RE::BSTEventSource<RE::TESTopicInfoEvent>*) override
			{
				if (!a_event || !a_event->speakerRef || a_event->type != RE::TESTopicInfoEvent::TopicInfoEventType::kTopicBegin) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const auto info = a_event->topicInfoFormID;
				const auto speaker = a_event->speakerRef->GetFormID();
				if (info == g_infoPay[0] || info == g_infoPay[1]) {
					SKSE::GetTaskInterface()->AddTask([speaker] { Pay(speaker); });
				} else if (info == g_infoReport[0] || info == g_infoReport[1]) {
					SKSE::GetTaskInterface()->AddTask([speaker] { Refused(speaker); });
				} else if (info == g_infoBounty) {
					SKSE::GetTaskInterface()->AddTask([speaker] { PayBounty(speaker); });
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		// ---------------------------------------------------------------- the co-save
		void OnSave(SKSE::SerializationInterface* a_intfc)
		{
			std::lock_guard lk(g_mtx);
			if (!a_intfc->OpenRecord(kRecReports, kCosaveVersion)) {
				return;
			}
			// withheld rises still looking for their crime are saved as reports without witnesses: they go back on at load
			a_intfc->WriteRecordData(static_cast<std::uint32_t>(g_reports.size() + g_withheld.size()));
			for (const auto& r : g_reports) {
				a_intfc->WriteRecordData(r.faction->GetFormID());
				a_intfc->WriteRecordData(static_cast<std::int32_t>(r.bounty));
				a_intfc->WriteRecordData(static_cast<std::uint32_t>(r.type));
				std::uint32_t n = 0;
				for (const auto& w : r.witnesses) {
					n += w.done ? 0 : 1;
				}
				a_intfc->WriteRecordData(n);
				for (const auto& w : r.witnesses) {
					if (!w.done) {
						a_intfc->WriteRecordData(w.formID);
						a_intfc->WriteRecordData(w.left);
					}
				}
			}
			for (const auto& h : g_withheld) {
				a_intfc->WriteRecordData(h.faction->GetFormID());
				a_intfc->WriteRecordData(static_cast<std::int32_t>(h.gold));
				a_intfc->WriteRecordData(static_cast<std::uint32_t>(CrimeType::kSteal));
				a_intfc->WriteRecordData(std::uint32_t{ 0 });
			}
		}

		void Clear()
		{
			g_reports.clear();
			g_withheld.clear();
			g_afterPay.clear();
			g_newCrimes.clear();
			g_silenced.clear();
			g_quiet.clear();
			g_seenCrimes.clear();
			g_lastBounty.clear();
			g_deathGuard.clear();
			g_primed = false;
			g_shownPrice = -1;
			g_shownBounty = -1;
		}

		void OnRevert(SKSE::SerializationInterface*)
		{
			std::lock_guard lk(g_mtx);
			Clear();
			g_inGame = false;
		}

		void OnLoad(SKSE::SerializationInterface* a_intfc)
		{
			std::lock_guard lk(g_mtx);
			std::uint32_t   type, version, length;
			while (a_intfc->GetNextRecordInfo(type, version, length)) {
				if (type != kRecReports || version != kCosaveVersion) {
					continue;
				}
				std::uint32_t count = 0;
				a_intfc->ReadRecordData(count);
				for (std::uint32_t i = 0; i < count; ++i) {
					RE::FormID    fac = 0;
					std::int32_t  bounty = 0;
					std::uint32_t crime = 0, n = 0;
					a_intfc->ReadRecordData(fac);
					a_intfc->ReadRecordData(bounty);
					a_intfc->ReadRecordData(crime);
					a_intfc->ReadRecordData(n);
					Report r;
					r.faction = a_intfc->ResolveFormID(fac, fac) ? RE::TESForm::LookupByID<RE::TESFaction>(fac) : nullptr;
					r.bounty = bounty;
					r.type = static_cast<CrimeType>(crime);
					for (std::uint32_t k = 0; k < n; ++k) {
						RE::FormID ref = 0;
						float      left = 0.0f;
						a_intfc->ReadRecordData(ref);
						a_intfc->ReadRecordData(left);
						auto* a = a_intfc->ResolveFormID(ref, ref) ? RE::TESForm::LookupByID<RE::Actor>(ref) : nullptr;
						if (a) {
							Witness w;
							w.handle = a->GetHandle();
							w.formID = ref;
							w.name = Name(a);
							w.female = Female(a);
							w.left = left;
							r.witnesses.push_back(w);
						}
					}
					if (!r.faction) {
						continue;
					}
					if (r.witnesses.empty()) {
						g_withheld.push_back({ r.faction, r.bounty, kMatchSeconds });  // goes straight back on
					} else {
						g_reports.push_back(std::move(r));
					}
				}
			}
			spdlog::info("Loaded: {} crime{} with witnesses waiting", g_reports.size(), g_reports.size() == 1 ? "" : "s");
		}
	}

	void Install()
	{
		auto* ser = SKSE::GetSerializationInterface();
		ser->SetUniqueID(kCosaveId);
		ser->SetSaveCallback(OnSave);
		ser->SetLoadCallback(OnLoad);
		ser->SetRevertCallback(OnRevert);

		REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_PlayerCharacter[0] };
		PlayerUpdate::func = vtbl.write_vfunc(0xAD, PlayerUpdate::thunk);
		spdlog::info("Hooked the player's update");
	}

	void OnDataLoaded()
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		auto  local = [&](RE::FormID a_id) { return dh ? dh->LookupForm(a_id, EspIds::kPlugin) : nullptr; };
		auto  id = [&](RE::FormID a_id) { auto* f = local(a_id); return f ? f->GetFormID() : 0; };
		g_faction = local(EspIds::kWitnessFaction) ? local(EspIds::kWitnessFaction)->As<RE::TESFaction>() : nullptr;
		g_price = local(EspIds::kPrice) ? local(EspIds::kPrice)->As<RE::TESGlobal>() : nullptr;
		g_glow = local(EspIds::kGlow) ? local(EspIds::kGlow)->As<RE::TESEffectShader>() : nullptr;
		g_topicPay = local(EspIds::kTopicPay) ? local(EspIds::kTopicPay)->As<RE::TESTopic>() : nullptr;
		g_topicBroke = local(EspIds::kTopicBroke) ? local(EspIds::kTopicBroke)->As<RE::TESTopic>() : nullptr;
		g_topicBounty = local(EspIds::kTopicBounty) ? local(EspIds::kTopicBounty)->As<RE::TESTopic>() : nullptr;
		g_guardBounty = local(EspIds::kGuardBounty) ? local(EspIds::kGuardBounty)->As<RE::TESGlobal>() : nullptr;
		g_infoBounty = id(EspIds::kInfoBounty1);
		g_infoPay[0] = id(EspIds::kInfoPay1);
		g_infoPay[1] = id(EspIds::kInfoPay2);
		g_infoReport[0] = id(EspIds::kInfoBroke1);
		g_infoReport[1] = id(EspIds::kInfoRefuse1);
		g_gold = RE::TESForm::LookupByID<RE::TESBoundObject>(EspIds::kGold);
		g_guards = RE::TESForm::LookupByID<RE::TESFaction>(EspIds::kGuardFaction);
		g_ready = g_faction && g_price && g_glow && g_topicPay && g_topicBroke && g_gold && g_infoPay[0] && g_infoPay[1] &&
		          g_infoReport[0] && g_infoReport[1] && g_topicBounty && g_guardBounty && g_infoBounty;
		if (!g_ready) {
			spdlog::critical("{} is missing or out of date: Hush Money does nothing (enable it in your load order)", EspIds::kPlugin);
			return;
		}
		RE::ScriptEventSourceHolder::GetSingleton()->AddEventSink<RE::TESTopicInfoEvent>(TopicSink::Get());
		spdlog::info("Ready");
	}

	void OnGameLoaded()
	{
		std::lock_guard lk(g_mtx);
		g_inGame = true;
		g_primed = false;  // the next frame takes the bounties and crimes as they stand
		g_recheck = 0.0f;
		g_shownPrice = -1;
		g_shownBounty = -1;
	}

	Status Snapshot()
	{
		Status          st;
		std::lock_guard lk(g_mtx);
		st.ready = g_ready && g_inGame;
		for (const auto& r : g_reports) {
			for (const auto& w : r.witnesses) {
				if (w.done) {
					continue;
				}
				WitnessRow row;
				row.name = w.name;
				row.crime = CrimeWord(r.type);
				row.price = Price(r);
				row.bounty = r.bounty;
				row.secondsLeft = (std::max)(0.0f, w.left);
				row.talking = w.talking;
				st.witnesses.push_back(std::move(row));
			}
		}
		return st;
	}
}
