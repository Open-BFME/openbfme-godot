// OpenBFME. GPL-3.0.
// Dock fields: RW 0xC87674 / 0xC686DC; BFME2 0xC702CC / 0xC51CE4.

#pragma once

#include "GameLogic/Module/DockUpdate.h"
#include "GameLogic/ObjectFilter.h"

class ModuleFactory;

class MonsterDockUpdateModuleData : public DockUpdateModuleData
{
public:
	ObjectFilter m_dockableObjectFilter;
	UnsignedInt m_dockedAnimationTime = 0;
	static void buildFieldParse(MultiIniFieldParse &p);
};

class MonsterDockUpdate : public DockUpdate
{
public:
	OBFME_MODULE_XFER(MonsterDockUpdate)
	MonsterDockUpdate(Thing *thing, const MonsterDockUpdateModuleData *data);

	static void registerClass(ModuleFactory &modules);
	bool isClearToApproach(const Object &docker) const override;
	void onApproachReached(Object &docker) override;
	void onEnterReached(Object &docker) override;
	void onDockReached(Object &docker) override;
	void onExitReached(Object &docker) override;
	bool isDockOpen() const override { return m_isDockOpen; }
	void setDockOpen(bool open) override { m_isDockOpen = open; }
	bool action(Object &docker, Object *drone) override;
	void crc(StateHasher &hasher) const override;

	bool dockedAnimationStarted() const { return m_dockedAnimationStarted; }
	UnsignedInt dockedAnimationEndFrame() const { return m_dockedAnimationEndFrame; }
	static std::string stopLine();

private:
	const MonsterDockUpdateModuleData *m_data;
	bool m_isDockOpen = true;
	bool m_dockedAnimationStarted = false;
	UnsignedInt m_dockedAnimationEndFrame = 0;
};
