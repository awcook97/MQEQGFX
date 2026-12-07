#include "MissingBuffs.h"

#include "ClassProfile.h"
#include "Skins.h"
#include "Widgets.h"

#include "../SettingsFile.h"
#include "../unitframes/UnitWindow.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <unordered_set>
#include <vector>

namespace eqgfx::ui {

using settings::json;

static constexpr const char* kKey = "MissingBuffs";

struct Entry
{
	std::string              label;
	std::vector<std::string> spells;
};

struct State
{
	bool               enabled = false;
	std::vector<Entry> entries;
	int                serial = -1;
	bool               editing = false;
};

static State s_state;

struct Missing
{
	std::string label;
	int         icon = -1;
};

static std::vector<Missing> s_missing;
static double               s_scanned = -10.0;
static std::vector<std::string> s_current;

static std::string Normalize(std::string s)
{
	for (char& c : s)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	for (const char* suffix : { " rk. iii", " rk. ii", " rk.iii", " rk.ii" })
	{
		const size_t n = std::strlen(suffix);
		if (s.size() > n && s.compare(s.size() - n, n, suffix) == 0)
		{
			s.erase(s.size() - n);
			break;
		}
	}
	while (!s.empty() && s.back() == ' ')
		s.pop_back();
	while (!s.empty() && s.front() == ' ')
		s.erase(s.begin());
	return s;
}

static std::vector<std::string> Alternatives(const std::string& spec)
{
	std::vector<std::string> out;
	size_t start = 0;
	while (start <= spec.size())
	{
		const size_t bar = spec.find('|', start);
		const std::string part = Normalize(spec.substr(start, bar == std::string::npos ? std::string::npos : bar - start));
		if (!part.empty())
			out.push_back(part);
		if (bar == std::string::npos)
			break;
		start = bar + 1;
	}
	return out;
}

static void Load()
{
	if (s_state.serial == ProfileSerial())
		return;
	s_state.serial = ProfileSerial();
	s_state.entries.clear();
	s_state.enabled = false;
	const json& root = ProfileRoot();
	const auto node = root.find(kKey);
	if (node == root.end() || !node->is_object())
		return;
	if (const auto on = node->find("enabled"); on != node->end())
		s_state.enabled = settings::AsBool(*on, false);
	const auto list = node->find("entries");
	if (list == node->end() || !list->is_array())
		return;
	for (const json& e : *list)
	{
		if (!e.is_object())
			continue;
		Entry entry;
		if (const auto l = e.find("label"); l != e.end())
			entry.label = settings::AsString(*l, "");
		if (const auto sp = e.find("spells"); sp != e.end() && sp->is_array())
			for (const json& n : *sp)
			{
				const std::string name = settings::AsString(n, "");
				if (!name.empty())
					entry.spells.push_back(name);
			}
		if (!entry.spells.empty())
		{
			if (entry.label.empty())
				entry.label = entry.spells.front();
			s_state.entries.push_back(std::move(entry));
		}
	}
}

static void Save()
{
	json list = json::array();
	for (const Entry& e : s_state.entries)
	{
		json spells = json::array();
		for (const std::string& s : e.spells)
			spells.push_back(s);
		list.push_back({ { "label", e.label }, { "spells", std::move(spells) } });
	}
	ProfileRoot()[kKey] = { { "enabled", s_state.enabled }, { "entries", std::move(list) } };
	MarkProfileDirty();
}

static void ScanBuffs()
{
	s_current.clear();
	if (!pLocalPC)
		return;
	const int n = pLocalPC->GetMaxEffects();
	for (int i = 0; i < n; ++i)
	{
		const EQ_Affect& a = pLocalPC->GetEffect(i);
		if (a.SpellID <= 0)
			continue;
		if (const EQ_Spell* sp = GetSpellByID(a.SpellID))
			s_current.push_back(Normalize(sp->Name));
	}
}

static bool Have(const std::string& want)
{
	for (const std::string& have : s_current)
		if (have == want || have.find(want) != std::string::npos)
			return true;
	return false;
}

static int IconFor(const std::string& spec)
{
	for (const std::string& alt : Alternatives(spec))
	{
		const std::string probe = alt;
		if (const EQ_Spell* sp = GetSpellByName(probe.c_str()); sp && sp->SpellIcon > 0)
			return sp->SpellIcon;
	}
	if (const EQ_Spell* sp = GetSpellByName(spec.c_str()); sp && sp->SpellIcon > 0)
		return sp->SpellIcon;
	return -1;
}

static void Refresh()
{
	const double now = ImGui::GetTime();
	if (now - s_scanned < 0.5)
		return;
	s_scanned = now;
	ScanBuffs();
	s_missing.clear();
	for (const Entry& e : s_state.entries)
	{
		int icon = -1;
		bool missing = false;
		for (const std::string& spec : e.spells)
		{
			bool any = false;
			for (const std::string& alt : Alternatives(spec))
				if (Have(alt))
				{
					any = true;
					break;
				}
			if (!any)
			{
				missing = true;
				if (icon < 0)
					icon = IconFor(spec);
			}
		}
		if (missing)
		{
			if (icon < 0 && !e.spells.empty())
				icon = IconFor(e.spells.front());
			s_missing.push_back({ e.label, icon });
		}
	}
}

static std::vector<std::string> CurrentBuffNames()
{
	std::vector<std::string> out;
	if (!pLocalPC)
		return out;
	std::unordered_set<std::string> seen;
	const int n = pLocalPC->GetMaxEffects();
	for (int i = 0; i < n; ++i)
	{
		const EQ_Affect& a = pLocalPC->GetEffect(i);
		if (a.SpellID <= 0)
			continue;
		const EQ_Spell* sp = GetSpellByID(a.SpellID);
		if (!sp || !sp->IsBeneficialSpell())
			continue;
		if (seen.insert(sp->Name).second)
			out.push_back(sp->Name);
	}
	return out;
}

static void Editor()
{
	static std::vector<std::string> s_buffs;
	static std::vector<char> s_pick;
	static char s_label[64] = {};
	static double s_listed = -10.0;
	if (ImGui::GetTime() - s_listed > 2.0)
	{
		s_listed = ImGui::GetTime();
		s_buffs = CurrentBuffNames();
		s_pick.resize(s_buffs.size(), 0);
	}

	bool changed = false;
	ImGui::TextWrapped("Lines you list here are shown only while they are missing. A line may hold several buffs "
		"(a combo such as a class Unity): it shows if any of them is missing. Write alternatives on one row "
		"with | (either one counts).");

	int remove = -1;
	for (size_t i = 0; i < s_state.entries.size(); ++i)
	{
		Entry& e = s_state.entries[i];
		ImGui::PushID(static_cast<int>(i));
		char label[64];
		std::snprintf(label, sizeof(label), "%s", e.label.c_str());
		ImGui::SetNextItemWidth(200.0f);
		if (ImGui::InputText("##label", label, sizeof(label)))
		{
			e.label = label;
			changed = true;
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("remove"))
			remove = static_cast<int>(i);
		std::string joined;
		for (const std::string& s : e.spells)
			joined += s + "\n";
		char text[1024];
		std::snprintf(text, sizeof(text), "%s", joined.c_str());
		if (ImGui::InputTextMultiline("##spells", text, sizeof(text), ImVec2(320.0f, 18.0f * (e.spells.size() + 1) + 8.0f)))
		{
			e.spells.clear();
			std::string cur;
			for (const char* c = text; *c; ++c)
			{
				if (*c == '\n')
				{
					if (!cur.empty())
						e.spells.push_back(cur);
					cur.clear();
				}
				else
					cur.push_back(*c);
			}
			if (!cur.empty())
				e.spells.push_back(cur);
			changed = true;
		}
		ImGui::Separator();
		ImGui::PopID();
	}
	if (remove >= 0)
	{
		s_state.entries.erase(s_state.entries.begin() + remove);
		changed = true;
	}

	ImGui::SeparatorText("add from my buffs");
	if (s_buffs.empty())
		ImGui::TextDisabled("no beneficial buffs on you right now");
	for (size_t i = 0; i < s_buffs.size(); ++i)
	{
		bool on = s_pick[i] != 0;
		if (ImGui::Checkbox(s_buffs[i].c_str(), &on))
			s_pick[i] = on ? 1 : 0;
	}
	const bool any = std::any_of(s_pick.begin(), s_pick.end(), [](char c) { return c != 0; });
	ImGui::BeginDisabled(!any);
	if (ImGui::Button("add each as its own line"))
	{
		for (size_t i = 0; i < s_buffs.size(); ++i)
			if (s_pick[i])
				s_state.entries.push_back({ s_buffs[i], { s_buffs[i] } });
		std::fill(s_pick.begin(), s_pick.end(), 0);
		changed = true;
	}
	ImGui::SetNextItemWidth(160.0f);
	ImGui::InputTextWithHint("##combo", "combo name, e.g. Druid Unity", s_label, sizeof(s_label));
	ImGui::SameLine();
	if (ImGui::Button("add as one combined line") && s_label[0])
	{
		Entry e;
		e.label = s_label;
		for (size_t i = 0; i < s_buffs.size(); ++i)
			if (s_pick[i])
				e.spells.push_back(s_buffs[i]);
		s_state.entries.push_back(std::move(e));
		std::fill(s_pick.begin(), s_pick.end(), 0);
		s_label[0] = 0;
		changed = true;
	}
	ImGui::EndDisabled();

	if (changed)
	{
		Save();
		s_scanned = -10.0;
	}
}

void SetMissingMode(bool on)
{
	for (unitframes::Window w : { unitframes::Window::Player, unitframes::Window::Target, unitframes::Window::Focus })
	{
		unitframes::WindowSettings& cfg = unitframes::SettingsFor(w);
		cfg.buffs.mode = on ? unitframes::BuffMode::Missing : unitframes::BuffMode::Icons;
		if (on)
			cfg.buffs.show = true;
	}
	unitframes::MarkSettingsDirty();
}

std::vector<std::pair<std::string, int>> MissingCustomLines()
{
	std::vector<std::pair<std::string, int>> out;
	if (ProfileClass().empty() || !pLocalPC)
		return out;
	Load();
	Refresh();
	for (const Missing& m : s_missing)
		out.emplace_back(m.label, m.icon);
	return out;
}

void DrawMissingBuffsOptions()
{
	Load();
	ImGui::TextWrapped("A unit window whose 'buffs show as' is set to 'missing' lists what is missing instead of buff "
		"icons: buff types someone in your group can cast (Aegolism, Haste, Focus, ...), and on an NPC the debuffs "
		"your group can land (Slow, Tash, Malo, Cripple, Snare). Lines from one class combine into its Unity. "
		"The list below adds your own buffs to your own frame.");
	s_state.editing = true;
	Editor();
}

bool MissingBuffsCommand(const char* szLine)
{
	char verb[MAX_STRING] = { 0 };
	GetArg(verb, szLine ? szLine : "", 1);
	if (ci_equals(verb, "on"))
		SetMissingMode(true);
	else if (ci_equals(verb, "off"))
		SetMissingMode(false);
	else if (ci_equals(verb, "add"))
	{
		std::string rest = GetNextArg(szLine, 1);
		rest.erase(std::remove(rest.begin(), rest.end(), '"'), rest.end());
		if (!rest.empty())
		{
			Load();
			const size_t eq = rest.find('=');
			Entry e;
			if (eq != std::string::npos)
			{
				e.label = rest.substr(0, eq);
				std::string list = rest.substr(eq + 1);
				size_t start = 0;
				while (start <= list.size())
				{
					const size_t comma = list.find(',', start);
					std::string part = list.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
					while (!part.empty() && part.front() == ' ')
						part.erase(part.begin());
					while (!part.empty() && part.back() == ' ')
						part.pop_back();
					if (!part.empty())
						e.spells.push_back(part);
					if (comma == std::string::npos)
						break;
					start = comma + 1;
				}
			}
			else
			{
				e.label = rest;
				e.spells.push_back(rest);
			}
			if (!e.spells.empty())
			{
				s_state.entries.push_back(std::move(e));
				s_state.enabled = true;
				Save();
				s_scanned = -10.0;
			}
		}
	}
	else
	{
		WriteChatf("\ag[MQEQGFX]\ax usage: /eqgfx ui missing on|off|add <buff> | add <label>=<buff>, <buff>, ...");
		return true;
	}
	const bool on = unitframes::SettingsFor(unitframes::Window::Player).buffs.mode == unitframes::BuffMode::Missing;
	WriteChatf("\ag[MQEQGFX]\ax missing buffs %s, %d custom lines", on ? "on" : "off",
		static_cast<int>(s_state.entries.size()));
	return true;
}

} // namespace eqgfx::ui
