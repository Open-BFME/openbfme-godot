// OpenBFME. GPL-3.0.
// See Common/CommandPoints.h for the target facts and the addresses.

#include "Common/CommandPoints.h"

#include "GameLogic/ObjectFilterMatch.h"
#include "Common/Xfer.h"

#include <algorithm>
#include <limits>

void CommandPoints::reset()
{
	// RW 0x6A8183
	m_usage = 0;
	m_bonus = 0;
	m_base = 0x64;
	m_territoryGood = 0;
	m_territoryEvil = 0;
	m_records.clear();
	m_scriptSet = false;
	m_initialized = false;
	m_scaleAll = false;
	m_lobbyPercent = 100;
}

std::int32_t scalePercentClamp(std::int64_t total, std::int32_t percent)
{
	if (total == 0 || percent == 0)
	{
		return 0;
	}
	const bool negative = (total < 0) != (percent < 0);
	const std::uint64_t absTotal = total < 0 ? (static_cast<std::uint64_t>(-(total + 1)) + 1u) : static_cast<std::uint64_t>(total);
	const std::uint64_t absPct = static_cast<std::uint64_t>(percent < 0 ? -static_cast<std::int64_t>(percent) : static_cast<std::int64_t>(percent));
	// Overflow-safe check for absTotal * absPct > INT64_MAX before dividing by 100.
	constexpr std::uint64_t kMaxI64 = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
	if (absTotal > kMaxI64 / absPct)
	{
		return negative ? std::numeric_limits<std::int32_t>::min() : std::numeric_limits<std::int32_t>::max();
	}
	const std::int64_t mag = static_cast<std::int64_t>((absTotal * absPct) / 100u);
	const std::int64_t signedVal = negative ? -mag : mag;
	return static_cast<std::int32_t>(std::clamp<std::int64_t>(signedVal, std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::max()));
}

void CommandPoints::init(int playerIndex, const CommandPointsSource &source)
{
	m_initialized = true;
	// RW 0x6A7C86: the index must be 0..19 (the caller checks); +0x14 = the index
	m_playerIndex = playerIndex;
	const int base = CpMath::add(CpMath::add(source.start, source.territoryGoodTerm), source.territoryEvilTerm); // RW 0x6A7ECA: edx + counters' products
	// RW 0x6A7DC7 .. 0x6A7DE2: the cap and the base are stored when no script set them or when they are larger than what a script left
	if (!m_scriptSet || source.cap > m_cap)
	{
		m_cap = source.cap;
	}
	if (!m_scriptSet || base > m_base)
	{
		m_base = base;
	}
	// RW 0x6A7DE2 .. 0x6A7E07: TheGameInfo exists and GameLogic + 0x114 == 3: cap = cap * TheGameInfo[+0x6C] / 100 (32-bit imul, idiv by 100)
	m_scaleAll = false;
	m_lobbyPercent = 100;
	if (source.applyLobbyPercent)
	{
		m_scaleAll = source.scaleAll;
		m_lobbyPercent = m_scaleAll ? source.lobbyPercent : 100;
		if (m_scaleAll)
		{
			m_cap = scalePercentClamp(static_cast<std::int64_t>(m_cap), source.lobbyPercent);
		}
		else
		{
			const std::int32_t product = CpMath::mul(source.lobbyPercent, m_cap); // imul: 32-bit, wraps
			m_cap = product / 100;                                               // cdq; idiv 100: truncates toward zero
		}
	}
}

void CommandPoints::setFromScript(int base, int cap)
{
	// RW 0x6A7ACD; clear OpenBFME scaling so script base and cap stay symmetric
	m_base = base;
	m_cap = cap;
	m_scriptSet = true;
	m_scaleAll = false;
	m_lobbyPercent = 100;
}

int CommandPoints::getLimit(const std::function<bool(const ObjectFilter &)> &recordFilterSatisfied) const
{
	// OpenBFME rule (not retail): when enabled, scale starting base, building bonuses, and active upgrade records before capping.
	if (m_scaleAll && m_lobbyPercent != 100)
	{
		std::int64_t total = static_cast<std::int64_t>(m_bonus) + static_cast<std::int64_t>(m_base);
		for (const Record &r : m_records)
		{
			if (!ObjectFilterMatch::isValid(r.filter.get()) || recordFilterSatisfied(*r.filter))
			{
				total += static_cast<std::int64_t>(r.value);
			}
		}
		const std::int32_t result = scalePercentClamp(total, m_lobbyPercent);
		return result > m_cap ? m_cap : result;
	}
	// RW 0x6A7B9F
	int total = CpMath::add(m_bonus, m_base);
	for (const Record &r : m_records)
	{
		if (!ObjectFilterMatch::isValid(r.filter.get()) || recordFilterSatisfied(*r.filter))
		{
			total = CpMath::add(total, r.value);
		}
	}
	return total > m_cap ? m_cap : total; // cmovg
}

bool CommandPoints::canAfford(int templateCommandPoints, bool armyOfDead, int limit) const
{
	// RW 0x6A7F79
	if (templateCommandPoints == 0)
	{
		return true;
	}
	const bool ok = CpMath::add(m_usage, templateCommandPoints) <= limit; // signed compare of the wrapped sum
	return armyOfDead ? true : ok;
}

void CommandPoints::addRecord(int value, std::uint32_t objectId, std::shared_ptr<const ObjectFilter> filter)
{
	Record r;
	r.value = value;
	r.objectId = objectId;
	r.filter = std::move(filter);
	m_records.push_back(std::move(r)); // RW 0x6A81AF push_back
}

bool CommandPoints::removeRecord(int value, std::uint32_t objectId)
{
	// RW 0x6A8033: the first record whose object id (+4) and value (+0) match
	for (size_t i = 0; i < m_records.size(); ++i)
	{
		if (m_records[i].objectId == objectId && m_records[i].value == value)
		{
			m_records.erase(m_records.begin() + (std::ptrdiff_t)i);
			return true;
		}
	}
	return false;
}

void CommandPoints::crc(StateHasher &h) const
{
	h.addI32(m_base);
	h.addI32(m_usage);
	h.addI32(m_bonus);
	h.addI32(m_cap);
	h.addI32(m_playerIndex);
	h.addI32(m_territoryGood);
	h.addI32(m_territoryEvil);
	h.addBool(m_scriptSet);
	h.addBool(m_initialized);
	h.addU32((std::uint32_t)m_records.size());
	for (const Record &r : m_records)
	{
		h.addI32(r.value);
		h.addU32(r.objectId);
		ObjectFilterMatch::crc(h, r.filter.get());
	}
	if (m_scaleAll)
	{
		// OpenBFME rule: hashed only when active so Original games keep identical hashes
		h.addBool(true);
		h.addI32(m_lobbyPercent);
	}
}

// lane SAVE-4a: OpenBFME native layout (the RotWK command point block of the player is not inventoried by name, docs/SAVES-RETAIL.md): the fields crc hashes,
// in its order, the records in list order; version 2 adds the opt-in Command Point Scaling fields
void CommandPoints::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	x.xferInt(&m_base);
	x.xferInt(&m_usage);
	x.xferInt(&m_bonus);
	x.xferInt(&m_cap);
	x.xferInt(&m_playerIndex);
	x.xferInt(&m_territoryGood);
	x.xferInt(&m_territoryEvil);
	x.xferBool(&m_scriptSet);
	x.xferBool(&m_initialized);
	x.xferVectorSize(m_records, 4 + 4 + 2); // value, object id, an absent filter (its version and flag)
	for (Record &r : m_records)
	{
		x.xferInt(&r.value);
		x.xferObjectID(&r.objectId); // an object id (the same u32)
		ObjectFilterMatch::xfer(x, r.filter);
	}
	if (v.current >= 2)
	{
		x.xferBool(&m_scaleAll);
		x.xferInt(&m_lobbyPercent);
	}
	else if (x.isLoading())
	{
		m_scaleAll = false;
		m_lobbyPercent = 100;
	}
}
