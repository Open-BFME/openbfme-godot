// OpenBFME. GPL-3.0.
//
// AICatalog (Commander v2; OpenBFME, not a port): what a player can make, and what that is good for, read from the loaded data. It is the build menu a human knows by
// heart: which button of which building makes what, what it costs, which upgrade unlocks it and where that is bought, what a farm earns and what a fortress adds to the
// army limit.
//
// Everything comes from templates, command sets, module data, upgrades and experience levels. No name is known here, so a mod's faction is read like a retail one.
//
// Not simulation state: a pure function of the data and of the roots (the templates the player has owned so far), so a loaded game builds the same one again. The items
// are in discovery order, which depends on nothing else.

#pragma once

#include "Common/INIDataTypes.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

class CommandButton;
class GameLogic;
class Object;
class PlayerTemplate;
class ThingTemplate;
class UpgradeTemplate;

class AICatalog
{
public:
	// a button of an item's control bar
	struct Offer
	{
		int at = -1;         ///< the item that has the button
		std::string set;     ///< the command set it is in
		int slot = -1;
		const CommandButton *button = nullptr;
	};
	// money that comes by itself
	struct Income
	{
		int amount = 0;                ///< each time, at full ground and without the diminishing return of many
		std::uint32_t interval = 0;    ///< frames
		float radius = 0.0f;           ///< the ground it lives on; 0: none needed
		bool highPriority = false;
		std::string upgrade;           ///< that raises it (the player's, or what `needs` filters), "" none
		float upgradeFactor = 1.0f;
	};
	struct Item
	{
		const ThingTemplate *tmpl = nullptr;
		bool structure = false, worker = false, hero = false, horde = false, wall = false, waterOnly = false;
		bool factory = false;       ///< a building that makes units which can fight
		int cost = 0;               ///< without the player's discounts
		int seconds = 0;
		int commandPoints = 0, commandPointBonus = 0;
		std::vector<Income> income;
		float claimRadius = 0.0f;   ///< the ground nobody else earns from once it stands, a farm's own included
		std::string ownSet;            ///< the command set it is made with, "" none
		std::vector<std::string> sets; ///< its command sets: its own first, then those its upgrades switch to
		std::map<std::string, std::vector<std::string>> setUpgrades; ///< which upgrades switch to a set, any of them; its own set needs none
		std::vector<Offer> makers;     ///< the buttons that make it
		bool livesOnGround() const ///< a farm; a fortress is paid too, but claims ground that it earns nothing from
		{
			return std::any_of(income.begin(), income.end(), [](const Income &i) { return i.radius > 0.0f; });
		}
	};
	struct Upgrade
	{
		const UpgradeTemplate *tmpl = nullptr;
		bool ofPlayer = false;      ///< of the whole player, else of one object
		std::vector<Offer> sellers; ///< the buttons that buy it
		std::vector<std::pair<int, int>> earned; ///< (item, rank): the item gets it with that experience level
	};

	// `roots`: names of templates, in an order every peer has
	void build(const GameLogic &logic, const PlayerTemplate &faction, const std::vector<std::string> &roots);

	const std::vector<Item> &items() const { return m_items; }
	const std::map<std::string, Upgrade> &upgrades() const { return m_upgrades; }
	int find(const ThingTemplate &tt) const; ///< -1: not in it
	int find(const std::string &name) const;
	// the offer to build `item` in the command set this worker has now (an upgrade may have switched it, with other buttons in the same slots); null: none
	const Offer *offerToBuild(int item, const Object &worker) const;
	int pointCost() const { return m_pointCost; } ///< thousandths of a resource: what a middling unit costs for each of its command points
	const std::vector<std::string> &problems() const { return m_problems; } ///< data that could not be read

private:
	std::vector<Item> m_items;
	int m_pointCost = 0;
	std::map<std::string, int> m_byName;
	std::map<std::string, Upgrade> m_upgrades;
	std::vector<std::string> m_problems;
};
