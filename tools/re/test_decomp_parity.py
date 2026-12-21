"""Unit tests for tools/re/decomp_parity.py (pure synthetic fixtures: no game files needed)."""
from __future__ import annotations

import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import decomp_parity as dp  # noqa: E402

REPO_ROOT = Path(__file__).resolve().parents[2]


def _write(path: Path, text: str) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    return path


def _make_minimal_repo(root: Path, status_text: str, engine_files: dict[str, str]) -> Path:
    _write(root / "engine" / "tests" / "data" / "module_status.tsv", status_text)
    for sub in dp.ENGINE_SUBDIRS:
        (root / sub).mkdir(parents=True, exist_ok=True)
    for rel, content in engine_files.items():
        _write(root / rel, content)
    return root


def test_strip_comments_preserves_strings_and_escapes():
    src = (
        'const char *a = "http://example.com/*not comment*/"; // line comment\n'
        'const char *b = "escaped \\" // still string";\n'
        "/* block\n"
        "   comment with \"quotes\" */\n"
        "char c = '/'; // trailing\n"
        'const FieldParse t[] = { { "RealField", proc, nullptr, 0 }, /* { "Commented", p, 0, 0 }, */ { nullptr, nullptr, nullptr, 0 } };\n'
    )
    cleaned = dp.strip_comments(src)
    assert '"http://example.com/*not comment*/"' in cleaned
    assert '"escaped \\" // still string"' in cleaned
    assert "line comment" not in cleaned
    assert "block" not in cleaned
    assert "Commented" not in cleaned
    assert '"RealField"' in cleaned


def test_canonical_name_normalization():
    assert dp.canonical_name("HordeContainModuleData") == "HordeContain"
    assert dp.canonical_name("GarrisonContainBehaviorData") == "GarrisonContain"
    assert dp.canonical_name("ActiveBodyModuleData") == "ActiveBody"
    assert dp.canonical_name("ns::WeaponData") == "Weapon"
    assert dp.canonical_name("Data") == "Data"
    assert dp.canonical_name("CastleBehavior") == "CastleBehavior"


def test_field_parse_p_add_inheritance_and_cycle_safety(tmp_path: Path):
    src_dir = tmp_path / "src"
    _write(
        src_dir / "BaseAndDerived.cpp",
        """
static const FieldParse kBaseTable[] = {
    { "BaseField", INI::parseReal, nullptr, 0 },
    // { "IgnoredCommentedField", INI::parseBool, nullptr, 0 },
    { "SharedCase", INI::parseInt, nullptr, 0 },
    { nullptr, nullptr, nullptr, 0 }
};

void BaseBehaviorModuleData::buildFieldParse(MultiIniFieldParse &p) {
    p.add(kBaseTable);
}

static const FieldParse kDerivedTable[] = {
    { "DerivedField", INI::parseBool, nullptr, 0 },
    { nullptr, nullptr, nullptr, 0 }
};

void DerivedBehaviorModuleData::buildFieldParse(MultiIniFieldParse &p) {
    BaseBehaviorModuleData::buildFieldParse(p);
    p.add(kDerivedTable);
}

// Intentional cycle between CycleA and CycleB must terminate cleanly.
static const FieldParse kCycleA[] = { { "Alpha", p, nullptr, 0 }, { nullptr, nullptr, nullptr, 0 } };
static const FieldParse kCycleB[] = { { "Beta", p, nullptr, 0 }, { nullptr, nullptr, nullptr, 0 } };
void CycleAModuleData::buildFieldParse(MultiIniFieldParse &p) {
    CycleBModuleData::buildFieldParse(p);
    p.add(kCycleA);
}
void CycleBModuleData::buildFieldParse(MultiIniFieldParse &p) {
    CycleAModuleData::buildFieldParse(p);
    p.add(kCycleB);
}

void InlineTableModuleData::buildFieldParse(MultiIniFieldParse &p) {
    static const FieldParse localTable[] = {
        { "InlineOnly", INI::parseReal, nullptr, 0 },
        { NULL, NULL, NULL, 0 }
    };
    p.add(localTable);
}

const FieldParse *helperFieldParse() {
    static const FieldParse table[] = {
        { "HelperField", INI::parseDurationReal, nullptr, 0 },
        { nullptr, nullptr, nullptr, 0 }
    };
    return table;
}

const FieldParse *PointerRetModuleData::getFieldParse() {
    static const FieldParse table[] = {
        { "PointerRetField", INI::parseBool, nullptr, 0 },
        { nullptr, nullptr, nullptr, 0 }
    };
    return table;
}

void PointerRetBehaviorData::buildFieldParse(MultiIniFieldParse &p) {
    p.add(helperFieldParse(), 0);
    p.add(PointerRetModuleData::getFieldParse(), 0);
}

Object *PointerRet::getTarget() const { return nullptr; }
const std::string &PointerRet::label() const { static std::string s; return s; }

// Two functions in the same .cpp defining local FieldParse rows[] must never bleed into each other.
void FirstLocalBehaviorData::buildFieldParse(MultiIniFieldParse &p) {
    static const FieldParse rows[] = {
        { "FirstOnlyField", INI::parseBool, nullptr, 0 },
        { nullptr, nullptr, nullptr, 0 }
    };
    p.add(rows, 0);
}

void SecondLocalBehaviorData::buildFieldParse(MultiIniFieldParse &p) {
    static const FieldParse rows[] = {
        { "SecondOnlyField", INI::parseBool, nullptr, 0 },
        { nullptr, nullptr, nullptr, 0 }
    };
    p.add(rows, 0);
}

enum class ShouldNotBeAClass : int { ValueA = 0 };
""",
    )
    # Cross-file non-static helper returning a file-scope table (like DieMuxContainFieldParse in TransportContainData.cpp)
    # plus UpgradeModuleData::buildBaseFieldParse forwarded inline and called both qualified and unqualified via inheritance.
    _write(
        src_dir / "HelperProvider.h",
        "const FieldParse *SharedDieMuxFieldParse();\n",
    )
    _write(
        src_dir / "HelperProvider.cpp",
        """
namespace {
static const FieldParse kSharedDieMux[] = {
    { "DeathTypes", INI::parseBitString32, nullptr, 0 },
    { "ExemptStatus", INI::parseBitString32, nullptr, 0 },
    { nullptr, nullptr, nullptr, 0 }
};
}
const FieldParse *SharedDieMuxFieldParse() {
    return kSharedDieMux;
}
const FieldParse *UnincludedGlobalHelper() {
    static const FieldParse t[] = { { "ShouldNotLeak", INI::parseInt, nullptr, 0 }, { nullptr, nullptr, nullptr, 0 } };
    return t;
}

namespace HelperTables {
const FieldParse *extraHelper() {
    static const FieldParse t[] = {
        { "NamespacedHelperField", INI::parseReal, nullptr, 0 },
        { nullptr, nullptr, nullptr, 0 }
    };
    return t;
}
}
""",
    )
    _write(
        src_dir / "UpgradeBase.h",
        """
struct UpgradeBaseModuleData {
    static void buildBaseFieldParse(MultiIniFieldParse &p);
    static void buildFieldParse(MultiIniFieldParse &p) { buildBaseFieldParse(p); }
};
struct DerivedUpgradeModuleData : public UpgradeBaseModuleData {
    static void buildFieldParse(MultiIniFieldParse &p);
};
""",
    )
    _write(
        src_dir / "UpgradeBase.cpp",
        """
#include "HelperProvider.h"
static const FieldParse kUpgradeMux[] = {
    { "TriggeredBy", INI::parseAsciiStringVector, nullptr, 0 },
    { "Permanent", INI::parseBool, nullptr, 0 },
    { nullptr, nullptr, nullptr, 0 }
};
void UpgradeBaseModuleData::buildBaseFieldParse(MultiIniFieldParse &p) {
    p.add(kUpgradeMux);
}
static const FieldParse kDerivedUpgrade[] = {
    { "BonusLevel", INI::parseInt, nullptr, 0 },
    { nullptr, nullptr, nullptr, 0 }
};
void DerivedUpgradeModuleData::buildFieldParse(MultiIniFieldParse &p) {
    buildBaseFieldParse(p);
    p.add(kDerivedUpgrade);
    p.add(SharedDieMuxFieldParse(), 0);
}
#define DM_ROWS(T) \
    { "DieMuxA", INI::parseBool, nullptr, 0 }, \
    { "DieMuxB", INI::parseInt, nullptr, 0 }
#define OBJ_ROWS \
    { "ObjectMacroField", INI::parseReal, nullptr, 0 }
#define ROW_MACRO(name, parse, field) { name, parse, nullptr, 0 }
#define FIELD_MACRO(T, name, field) { name, INI::parseReal, nullptr, 0 }
static const FieldParse kQualifiedUser[] = {
    DM_ROWS(QualifiedUserModuleData),
    OBJ_ROWS,
    { "SpawnCount", INI::parseInt, nullptr, 0 },
    ROW_MACRO("MacroField", INI::parseReal, m_macro),
    FIELD_MACRO(QualifiedUserModuleData, "SecondArgField", m_second),
    UNKNOWN_MACRO("NotGuessed"),
    { nullptr, nullptr, nullptr, 0 }
};
#undef DM_ROWS
#undef OBJ_ROWS
#undef ROW_MACRO
#undef FIELD_MACRO
static const FieldParse kAltBranch[] = {
    { "ModBranchField", INI::parseBool, nullptr, 0 },
    { nullptr, nullptr, nullptr, 0 }
};
void QualifiedUserModuleData::buildFieldParse(MultiIniFieldParse &p) {
    UpgradeBaseModuleData::buildBaseFieldParse(p);
    p.add(kQualifiedUser);
    p.add(ModEngineFeatures::has(ModEngineFeature::Demo) ? kAltBranch : kQualifiedUser);
    p.add(HelperTables::extraHelper());
    p.add(WrongNs::extraHelper());
    p.add(dynamicVec.data());
    p.add(PointerRetModuleData::getFieldParse(true), 0);
    p.add(PointerRetModuleData::getFieldParse(someFlag), 0);
    p.add(BoolParamModuleData::getFieldParse(), 0);
}

const FieldParse *BoolParamModuleData::getFieldParse(bool horde) {
    static const FieldParse table[] = {
        { "CrewMax", INI::parseInt, nullptr, 0 },
        { "TransferSelection", INI::parseBool, nullptr, 0 },
        { nullptr, nullptr, nullptr, 0 }
    };
    static const FieldParse hordeTable[] = {
        table[0], { nullptr, nullptr, nullptr, 0 }
    };
    return horde ? hordeTable : table;
}
void PlainBoolUserBehaviorData::buildFieldParse(MultiIniFieldParse &p) {
    p.add(BoolParamModuleData::getFieldParse(false), 0);
}
void HordeBoolUserBehaviorData::buildFieldParse(MultiIniFieldParse &p) {
    p.add(BoolParamModuleData::getFieldParse(true), 0);
}
void OrphanParentCallerData::buildFieldParse(MultiIniFieldParse &p) {
    MissingParentModuleData::buildFieldParse(p);
    buildBaseFieldParse(p);
    p.add(UnincludedGlobalHelper());
    p.add(extraHelper());
}

static const FieldParse kCollidingTable[] = {
    { "FirstColliding", INI::parseInt, nullptr, 0 },
    { nullptr, nullptr, nullptr, 0 }
};
static const FieldParse kCollidingTable[] = {
    { "SecondColliding", INI::parseInt, nullptr, 0 },
    { nullptr, nullptr, nullptr, 0 }
};
void CollidingTableUserData::buildFieldParse(MultiIniFieldParse &p) {
    p.add(kCollidingTable);
}
""",
    )
    classes = dp.scan_source_tree([src_dir], src_dir)
    assert classes["BaseBehavior"].fields == ["BaseField", "SharedCase"]
    assert classes["DerivedBehavior"].fields == ["BaseField", "SharedCase", "DerivedField"]
    assert classes["DerivedBehavior"].own_fields == ["DerivedField"]
    assert classes["CycleA"].fields == ["Beta", "Alpha"]
    assert classes["CycleB"].fields == ["Alpha", "Beta"]
    assert classes["InlineTable"].fields == ["InlineOnly"]
    assert classes["PointerRet"].fields == ["PointerRetField", "HelperField"]
    assert "getTarget" in classes["PointerRet"].methods
    assert "label" in classes["PointerRet"].methods
    assert classes["FirstLocal"].fields == ["FirstOnlyField"]
    assert classes["SecondLocal"].fields == ["SecondOnlyField"]
    assert "ShouldNotBeAClass" not in classes
    assert classes["UpgradeBase"].fields == ["TriggeredBy", "Permanent"]
    assert classes["DerivedUpgrade"].fields == ["TriggeredBy", "Permanent", "BonusLevel", "DeathTypes", "ExemptStatus"]
    assert classes["QualifiedUser"].fields == [
        "TriggeredBy",
        "Permanent",
        "DieMuxA",
        "DieMuxB",
        "ObjectMacroField",
        "SpawnCount",
        "MacroField",
        "SecondArgField",
        "NamespacedHelperField",
    ]
    assert classes["QualifiedUser"].unresolved_field_refs == {
        "ModEngineFeatures::has(ModEngineFeature::Demo) ? kAltBranch : kQualifiedUser",
        "WrongNs::extraHelper",
        "dynamicVec.data()",
        "macro:UNKNOWN_MACRO",
        "PointerRetModuleData::getFieldParse(true)",
        "PointerRetModuleData::getFieldParse(someFlag)",
        "BoolParamModuleData::getFieldParse",
    }
    assert classes["PlainBoolUser"].fields == ["CrewMax", "TransferSelection"]
    assert classes["HordeBoolUser"].fields == ["CrewMax"]
    assert classes["OrphanParentCaller"].unresolved_field_refs == {
        "MissingParentModuleData::buildFieldParse",
        "buildBaseFieldParse",
        "UnincludedGlobalHelper",
        "extraHelper",
    }
    assert classes["CollidingTableUser"].fields == []
    assert classes["CollidingTableUser"].unresolved_field_refs == {"ambiguous:kCollidingTable"}


def test_case_sensitive_field_diff_and_method_extraction(tmp_path: Path):
    decomp = tmp_path / "decomp"
    repo = tmp_path / "repo"

    _write(
        decomp / "ActiveBody.h",
        """
class ActiveBody {
public:
    void setMaxHealth(float v);
    void onDamageTaken() const { if (true) { return; } }
    ~ActiveBody();
};
""",
    )
    _write(
        decomp / "ActiveBody.cpp",
        """
static const FieldParse kActiveBody[] = {
    { "MaxHealth", INI::parseReal, nullptr, 0 },
    { "SharedField", INI::parseReal, nullptr, 0 },
    { "MissingInEngine", INI::parseBool, nullptr, 0 },
    { nullptr, nullptr, nullptr, 0 }
};
void ActiveBodyModuleData::buildFieldParse(MultiIniFieldParse &p) {
    p.add(kActiveBody);
}
ActiveBody::ActiveBody() {}
void ActiveBody::update() {
    if (true) { for (int i = 0; i < 1; ++i) {} }
}
void ActiveBody::onlyInDecomp() {}
""",
    )

    _make_minimal_repo(
        repo,
        "ActiveBodyModuleData\tBehavior\tported\n\nMissingMod\tBehavior\tmissing\n",
        {
            "engine/src/GameLogic/ActiveBody.cpp": """
// RW 0x8C3841, BFME2 0x8C1000
static const FieldParse kActiveBodyFieldParse[] = {
    { "MaxHealth", INI::parseReal, nullptr, 0 },
    { "SHAREDFIELD", INI::parseReal, nullptr, 0 },
    { "ExtraInEngine", INI::parseBool, nullptr, 0 },
    { nullptr, nullptr, nullptr, 0 }
};
void ActiveBodyModuleData::buildFieldParse(MultiIniFieldParse &p) {
    p.add(kActiveBodyFieldParse);
}
void ActiveBody::setMaxHealth(float v) {}
void ActiveBody::update() {}
void ActiveBody::engineHelper() {}
""",
        },
    )

    status_rows = dp.load_module_status(repo / "engine/tests/data/module_status.tsv")
    eng = dp.scan_source_tree([repo / "engine/src/GameLogic"], repo)
    dec = dp.scan_source_tree([decomp], decomp)
    report = dp.build_report(status_rows, eng, dec)

    summary = report["summary"]
    assert summary["total_modules"] == 2
    assert summary["by_status"]["ported"] == {
        "total": 1,
        "with_decomp": 1,
        "missing_fields": 2,
        "missing_methods": 2,
    }
    assert summary["by_status"]["missing"] == {
        "total": 1,
        "with_decomp": 0,
        "missing_fields": 0,
        "missing_methods": 0,
    }

    mod = next(m for m in report["modules"] if m["class"] == "ActiveBodyModuleData")
    assert mod["has_engine"] is True
    assert mod["has_decomp"] is True
    assert report["extra_decomp_classes"] == []
    # INI findFieldParse uses strcmp: case-only mismatch ("SharedField" vs "SHAREDFIELD") is missing/extra.
    assert mod["missing_fields"] == ["MissingInEngine", "SharedField"]
    assert mod["extra_engine_fields"] == ["ExtraInEngine", "SHAREDFIELD"]
    assert mod["missing_methods"] == ["onDamageTaken", "onlyInDecomp"]
    assert mod["engine_only_methods"] == ["engineHelper"]
    assert mod["rw_cites"] == 1
    assert mod["bfme2_cites"] == 1


def test_unresolved_decomp_field_refs_mark_fields_unverified(tmp_path: Path):
    decomp = tmp_path / "decomp"
    repo = tmp_path / "repo"

    _write(
        decomp / "UnverifiedMod.cpp",
        """
static const FieldParse kUnverified[] = {
    { "KnownField", INI::parseInt, nullptr, 0 },
    MY_HEADER_MACRO("UnknownRow"),
    { nullptr, nullptr, nullptr, 0 }
};
void UnverifiedModModuleData::buildFieldParse(MultiIniFieldParse &p) {
    p.add(kUnverified);
    p.add(MissingHelper::table());
}
void ExtraUnverifiedData::buildFieldParse(MultiIniFieldParse &p) {
    p.add(ExtraMissing::table());
}
""",
    )
    _make_minimal_repo(
        repo,
        "UnverifiedMod\tBehavior\tported\n",
        {
            "engine/src/GameLogic/UnverifiedMod.cpp": "void UnverifiedMod::tick() {}\n",
        },
    )

    status_rows = dp.load_module_status(repo / "engine/tests/data/module_status.tsv")
    eng = dp.scan_source_tree([repo / "engine/src/GameLogic"], repo)
    dec = dp.scan_source_tree([decomp], decomp)
    report = dp.build_report(status_rows, eng, dec)

    assert report["summary"]["by_status"]["ported"]["missing_fields"] == 0
    assert report["summary"]["total_missing_fields"] == 0
    assert report["summary"]["total_missing_fields_ported_or_parsed"] == 0
    assert report["summary"]["unverified_decomp_field_refs"] == 3
    mod = report["modules"][0]
    assert mod["fields_unverified"] is True
    assert mod["unresolved_decomp_field_refs"] == ["MissingHelper::table", "macro:MY_HEADER_MACRO"]
    assert mod["missing_fields"] == ["KnownField"]
    extra = report["extra_decomp_classes"][0]
    assert extra["class"] == "ExtraUnverified"
    assert extra["fields_unverified"] is True
    assert extra["unresolved_decomp_field_refs"] == ["ExtraMissing::table"]
    md = dp.render_markdown(report)
    assert "## Top Ported / Parsed-Only Modules Missing `FieldParse` Fields\n\n_None._" in md
    assert "decomp: **3**" in md


def test_cli_json_md_determinism_only_filter_and_xmap(tmp_path: Path):
    decomp = tmp_path / "decomp"
    repo = tmp_path / "repo"
    xmap_csv = tmp_path / "rw_map.csv"

    _write(
        decomp / "Foo.cpp",
        """
static const FieldParse kFoo[] = { { "FooVal", p, nullptr, 0 }, { nullptr, nullptr, nullptr, 0 } };
void FooModuleData::buildFieldParse(MultiIniFieldParse &p) { p.add(kFoo); }
void Foo::tick() {}
void Bar::tick() {}
void ExtraClass::helper() {}
""",
    )
    _make_minimal_repo(
        repo,
        "class\ttype\tstatus\nFoo\tBehavior\tparsed-only\nBar\tBehavior\tmissing\n",
        {
            "engine/src/GameLogic/Foo.cpp": "void Foo::localFn() {}\n",
        },
    )
    _write(
        xmap_csv,
        "rotwk_rva,size,tier,score,how,bfme2_rva,bfme2_size,decomp_status,decomp_cpp,decomp_source,decomp_name,decomp_qualname,tu,near_source,subsystem,rotwk_name,rtti,rotwk_file\n"
        "0x1000,32,A,1.0,exact,0x1000,32,authored,1.0,Foo.cpp,tick,GameLogic::Foo::tick,Foo,Foo.cpp,GameLogic,tick,Foo,Foo.cpp\n"
        "0x1100,16,-,0.0,none,,,none,,Foo.cpp,onlyRotwk,GameLogic::Foo::onlyRotwk,Foo,Foo.cpp,GameLogic,onlyRotwk,Foo,Foo.cpp\n"
        "0x2000,16,B,0.95,shape,0x2000,16,authored,1.0,Bar.cpp,tick,Bar::tick,Bar,Bar.cpp,GameLogic,tick,Bar,Bar.cpp\n"
        "0x3000,16,C,0.8,shape,0x3000,16,none,,,,,,,,,\n",
    )

    out_json_1 = tmp_path / "r1.json"
    out_md_1 = tmp_path / "r1.md"
    out_json_2 = tmp_path / "r2.json"
    out_md_2 = tmp_path / "r2.md"

    rc1 = dp.main([
        "--decomp", str(decomp),
        "--repo", str(repo),
        "--xmap", str(xmap_csv),
        "--out-json", str(out_json_1),
        "--out-md", str(out_md_1),
    ])
    rc2 = dp.main([
        "--decomp", str(decomp),
        "--repo", str(repo),
        "--xmap", str(xmap_csv),
        "--out-json", str(out_json_2),
        "--out-md", str(out_md_2),
    ])
    assert rc1 == 0
    assert rc2 == 0
    assert out_json_1.read_text(encoding="utf-8") == out_json_2.read_text(encoding="utf-8")
    assert out_md_1.read_text(encoding="utf-8") == out_md_2.read_text(encoding="utf-8")

    data = json.loads(out_json_1.read_text(encoding="utf-8"))
    assert data["summary"]["xmap_loaded"] is True
    assert data["summary"]["xmap_unattributed_rows"] == 1
    assert data["summary"]["xmap_unattributed_tiers"] == {"C": 1}
    assert data["summary"]["extra_decomp_class_count"] == 1
    assert data["extra_decomp_classes"][0]["class"] == "ExtraClass"
    foo = next(m for m in data["modules"] if m["class"] == "Foo")
    assert foo["xmap"]["tiers"] == {"-": 1, "A": 1}
    assert foo["xmap"]["matched_count"] == 1
    assert foo["xmap"]["decomp_cpp_count"] == 1
    assert foo["xmap"]["examples"] == ["GameLogic::Foo::onlyRotwk", "GameLogic::Foo::tick"]

    md = out_md_1.read_text(encoding="utf-8")
    assert "## Summary" in md
    assert "## Top Ported / Parsed-Only Modules Missing `FieldParse` Fields" in md
    assert "## Unported Modules With Decomp C++ Available" in md
    assert "## Modules With Largest Method Gaps" in md
    assert "## Extra Decomp Classes Not in `module_status.tsv`" in md
    assert "A:1" in md
    assert "xmap rows without class attribution: **1** (`C:1`)" in md

    # --only filter narrows modules and extra classes
    filtered_json = tmp_path / "filtered.json"
    rc3 = dp.main([
        "--decomp", str(decomp),
        "--repo", str(repo),
        "--only", "foo",
        "--out-json", str(filtered_json),
    ])
    assert rc3 == 0
    fdata = json.loads(filtered_json.read_text(encoding="utf-8"))
    assert [m["class"] for m in fdata["modules"]] == ["Foo"]
    assert fdata["extra_decomp_classes"] == []


def test_loud_failures(tmp_path: Path, capsys):
    repo = tmp_path / "repo"
    _make_minimal_repo(
        repo,
        "ActiveBody\tBehavior\tported\n",
        {"engine/src/GameLogic/A.cpp": "void ActiveBody::tick() {}\n"},
    )
    empty_decomp = tmp_path / "empty_decomp"
    empty_decomp.mkdir()
    good_decomp = tmp_path / "good_decomp"
    _write(good_decomp / "A.cpp", "void ActiveBody::tick() {}\n")

    # Missing --decomp directory
    assert dp.main(["--decomp", str(tmp_path / "does_not_exist"), "--repo", str(repo)]) == 1
    assert "does not exist" in capsys.readouterr().err

    # Empty --decomp directory (no C++ files)
    assert dp.main(["--decomp", str(empty_decomp), "--repo", str(repo)]) == 1
    assert "No C/C++ source files found" in capsys.readouterr().err

    # Missing --module-status
    assert dp.main([
        "--decomp", str(good_decomp),
        "--repo", str(repo),
        "--module-status", str(tmp_path / "nope.tsv"),
    ]) == 1
    assert "module_status.tsv not found" in capsys.readouterr().err

    # Bad TSV header
    bad_tsv = _write(tmp_path / "bad.tsv", "wrong\tcol\thead\nFoo\tBehavior\tported\n")
    assert dp.main([
        "--decomp", str(good_decomp),
        "--repo", str(repo),
        "--module-status", str(bad_tsv),
    ]) == 1
    assert "Malformed module_status.tsv" in capsys.readouterr().err

    # Missing --xmap
    assert dp.main([
        "--decomp", str(good_decomp),
        "--repo", str(repo),
        "--xmap", str(tmp_path / "missing_map.csv"),
    ]) == 1
    assert "xmap file not found" in capsys.readouterr().err

    # Empty / header-only module_status.tsv
    empty_tsv = _write(tmp_path / "empty.tsv", "class\ttype\tstatus\n")
    assert dp.main([
        "--decomp", str(good_decomp),
        "--repo", str(repo),
        "--module-status", str(empty_tsv),
    ]) == 1
    assert "no module rows" in capsys.readouterr().err

    # Duplicate class in module_status.tsv (exact and canonical)
    dup_tsv = _write(tmp_path / "dup.tsv", "ActiveBody\tBehavior\tported\nActiveBodyModuleData\tBehavior\tported\n")
    assert dp.main([
        "--decomp", str(good_decomp),
        "--repo", str(repo),
        "--module-status", str(dup_tsv),
    ]) == 1
    assert "Duplicate canonical class" in capsys.readouterr().err

    # Malformed decomp_cpp in xmap
    bad_xmap = _write(tmp_path / "bad_xmap.csv", "tier,decomp_qualname,decomp_cpp\nA,Foo::tick,not_a_float\n")
    assert dp.main([
        "--decomp", str(good_decomp),
        "--repo", str(repo),
        "--xmap", str(bad_xmap),
    ]) == 1
    assert "Invalid decomp_cpp" in capsys.readouterr().err

    # Header-only xmap (no class entries) must fail loudly
    empty_xmap = _write(tmp_path / "empty_xmap.csv", "tier,decomp_qualname,decomp_cpp\n")
    assert dp.main([
        "--decomp", str(good_decomp),
        "--repo", str(repo),
        "--xmap", str(empty_xmap),
    ]) == 1
    assert "no class entries" in capsys.readouterr().err

    # Unterminated FieldParse table must fail loudly
    broken_decomp = tmp_path / "broken_decomp"
    _write(
        broken_decomp / "Broken.cpp",
        'static const FieldParse kBroken[] = {\n    { "FieldA", INI::parseInt, nullptr, 0 },\n',
    )
    assert dp.main([
        "--decomp", str(broken_decomp),
        "--repo", str(repo),
    ]) == 1
    assert "Unterminated FieldParse table" in capsys.readouterr().err

    # Partial --repo missing one of ENGINE_SUBDIRS must fail loudly instead of silently skipping it
    partial_repo = tmp_path / "partial_repo"
    _write(partial_repo / "engine/tests/data/module_status.tsv", "ActiveBody\tBehavior\tported\n")
    _write(partial_repo / "engine/src/GameLogic/A.cpp", "void ActiveBody::tick() {}\n")
    assert dp.main([
        "--decomp", str(good_decomp),
        "--repo", str(partial_repo),
    ]) == 1
    assert "Source directory not found" in capsys.readouterr().err


def test_real_module_status_tsv_smoke(tmp_path: Path):
    decomp = tmp_path / "synth_decomp"
    _write(
        decomp / "ActiveBody.cpp",
        """
static const FieldParse kActiveBody[] = {
    { "MaxHealth", INI::parseReal, nullptr, 0 },
    { "SyntheticOnlyField", INI::parseBool, nullptr, 0 },
    { nullptr, nullptr, nullptr, 0 }
};
void ActiveBodyModuleData::buildFieldParse(MultiIniFieldParse &p) {
    p.add(kActiveBody);
}
void ActiveBody::tick() {}
""",
    )
    out_json = tmp_path / "real_parity.json"
    rc = dp.main([
        "--decomp", str(decomp),
        "--repo", str(REPO_ROOT),
        "--out-json", str(out_json),
    ])
    assert rc == 0
    data = json.loads(out_json.read_text(encoding="utf-8"))
    expected_rows = sum(
        1
        for line in (REPO_ROOT / "engine/tests/data/module_status.tsv").read_text(encoding="utf-8").splitlines()
        if line.strip()
    )
    assert data["summary"]["total_modules"] == expected_rows
    active = next(m for m in data["modules"] if m["class"] == "ActiveBody")
    assert active["missing_fields"] == ["SyntheticOnlyField"]
    assert active["has_engine"] is True
    assert active["has_decomp"] is True


def test_adversarial_edge_cases(tmp_path: Path):
    src = tmp_path / "src"
    _write(
        src / "Provider.cpp",
        """
namespace HelperNs {
static const FieldParse *secretHelper() {
    static const FieldParse t[] = { { "SecretStatic", INI::parseInt, nullptr, 0 }, { nullptr, nullptr, nullptr, 0 } };
    return t;
}
namespace {
const FieldParse *anonHelper() {
    static const FieldParse t[] = { { "SecretAnon", INI::parseInt, nullptr, 0 }, { nullptr, nullptr, nullptr, 0 } };
    return t;
}
}
}
const FieldParse *freeCondHelper(bool flag) {
    static const FieldParse a[] = { { "BranchA", INI::parseInt, nullptr, 0 }, { nullptr, nullptr, nullptr, 0 } };
    static const FieldParse b[] = { { "BranchB", INI::parseInt, nullptr, 0 }, { nullptr, nullptr, nullptr, 0 } };
    return flag ? a : b;
}
""",
    )
    _write(
        src / "Provider.h",
        "const FieldParse *freeCondHelper(bool flag);\n",
    )
    _write(
        src / "Consumer.cpp",
        """
#include "Provider.h"
static const FieldParse kBaseOnly[] = { { "BaseOnly", INI::parseInt, nullptr, 0 }, { nullptr, nullptr, nullptr, 0 } };
static const FieldParse kParentExtra[] = { { "ParentExtra", INI::parseInt, nullptr, 0 }, { nullptr, nullptr, nullptr, 0 } };
void SplitParentModuleData::buildBaseFieldParse(MultiIniFieldParse &p) {
    p.add(kBaseOnly);
}
void SplitParentModuleData::buildFieldParse(MultiIniFieldParse &p) {
    buildBaseFieldParse(p);
    p.add(kParentExtra);
}
void SplitChildModuleData::buildFieldParse(MultiIniFieldParse &p) {
    SplitParentModuleData::buildBaseFieldParse(p);
}

const FieldParse *IfBoolModuleData::getFieldParse(bool horde) {
    static const FieldParse a[] = { { "NormalOnly", INI::parseInt, nullptr, 0 }, { nullptr, nullptr, nullptr, 0 } };
    static const FieldParse b[] = { { "HordeOnly", INI::parseInt, nullptr, 0 }, { nullptr, nullptr, nullptr, 0 } };
    if (horde) { return b; }
    return a;
}
void BadIndexModuleData::buildFieldParse(MultiIniFieldParse &p) {
    static const FieldParse base[] = {
        UNKNOWN_SLOT("RealZero"),
        { "RealOne", INI::parseInt, nullptr, 0 },
        { nullptr, nullptr, nullptr, 0 }
    };
    static const FieldParse derived[] = {
        base[0],
        { nullptr, nullptr, nullptr, 0 }
    };
    p.add(derived);
}
void LeakCheckModuleData::buildFieldParse(MultiIniFieldParse &p) {
    p.add(HelperNs::secretHelper());
    p.add(HelperNs::anonHelper());
    p.add(freeCondHelper());
    p.add(IfBoolModuleData::getFieldParse());
    p.add(kUnterminated;
}
""",
    )
    classes = dp.scan_source_tree([src], src)
    assert classes["SplitParent"].fields == ["BaseOnly", "ParentExtra"]
    assert classes["SplitChild"].fields == ["BaseOnly"]
    assert classes["BadIndex"].fields == ["RealOne"]
    assert "index:base[0]" in classes["BadIndex"].unresolved_field_refs
    assert classes["LeakCheck"].fields == []
    assert classes["LeakCheck"].unresolved_field_refs == {
        "HelperNs::secretHelper",
        "HelperNs::anonHelper",
        "conditional:freeCondHelper",
        "conditional:IfBoolModuleData::getFieldParse",
        "p.add(kUnterminated;",
    }

    # Negative decomp_cpp rejected; "/" decomp_source counted as unattributed rather than empty class ""
    neg_xmap = _write(tmp_path / "neg.csv", "tier,decomp_qualname,decomp_cpp\nA,Foo::tick,-1.0\n")
    try:
        dp.load_xmap(neg_xmap)
        raise AssertionError("Expected ParityError on negative decomp_cpp")
    except dp.ParityError as exc:
        assert "Invalid decomp_cpp" in str(exc)

    slash_xmap = _write(
        tmp_path / "slash.csv",
        "tier,decomp_qualname,decomp_cpp,decomp_source\nA,Foo::tick,1.0,Foo.cpp\nB,,0.0,/\n",
    )
    xm = dp.load_xmap(slash_xmap)
    assert list(xm.by_class.keys()) == ["Foo"]
    assert xm.unattributed_rows == 1
    assert xm.unattributed_tiers == {"B": 1}

    # Section 5 renders `unverified` for unverified extra_decomp_classes and --only matches raw_names
    status_rows = [dp.ModuleStatusRow(cls="TrackedMod", mod_type="Behavior", status="ported")]
    dec_classes = {
        "Beta": dp.ClassInfo(
            canonical="Beta",
            raw_names={"BetaModuleData"},
            fields=["F1"],
            unresolved_field_refs={"Missing::tbl"},
        )
    }
    rep = dp.build_report(status_rows, {}, dec_classes, only="ModuleData")
    assert [e["class"] for e in rep["extra_decomp_classes"]] == ["Beta"]
    md = dp.render_markdown(rep)
    assert "| `Beta` | no | 1 | `unverified` | 0 |" in md


def test_type_aliases_base_field_inheritance_boilerplate_and_decomp_roots(tmp_path: Path):
    decomp = tmp_path / "bfme2_rebuild"
    repo = tmp_path / "repo"

    # Simulate BFME2-Rebuild layout with src/Code, include, and bundled reference/ (Zero Hour)
    _write(
        decomp / "include" / "BaseBody.h",
        """
class BaseBody {
public:
    void GetSnapshotName();
    void friend_newModuleData();
    void containSlot11();
    void rva0045523A();
    void realMissingMethod();
};
""",
    )
    _write(
        decomp / "src" / "Code" / "BaseBody.cpp",
        """
static const FieldParse kBase[] = {
    { "MaxHealth", INI::parseReal, nullptr, 0 },
    { nullptr, nullptr, nullptr, 0 }
};
void BaseBodyModuleData::buildFieldParse(MultiIniFieldParse &p) { p.add(kBase); }
""",
    )
    _write(
        decomp / "reference" / "ZeroHour" / "Overlord.cpp",
        """
static const FieldParse kOverlord[] = { { "ZHOnly", INI::parseInt, nullptr, 0 }, { nullptr, nullptr, nullptr, 0 } };
void OverlordContainModuleData::buildFieldParse(MultiIniFieldParse &p) { p.add(kOverlord); }
""",
    )

    # Engine side: file-local `using Data = ...;` alias + thin subclass inheriting C++ base fields
    _make_minimal_repo(
        repo,
        "BaseBody\tBehavior\tported\nThinBody\tBehavior\tported\n",
        {
            "engine/src/GameLogic/Bodies.h": """
class BaseBody {};
class ThinBody : public BaseBody {};
""",
            "engine/src/GameLogic/Bodies.cpp": """
using Data = BaseBodyModuleData;
static const FieldParse kBaseFields[] = {
    { "MaxHealth", INI::parseReal, nullptr, 0 },
    { nullptr, nullptr, nullptr, 0 }
};
void Data::buildFieldParse(MultiIniFieldParse &p) { p.add(kBaseFields); }
void BaseBody::tick() {}
""",
        },
    )

    out_json = tmp_path / "out.json"
    out_md = tmp_path / "out.md"
    assert dp.main([
        "--decomp", str(decomp),
        "--repo", str(repo),
        "--out-json", str(out_json),
        "--out-md", str(out_md),
    ]) == 0
    data = json.loads(out_json.read_text(encoding="utf-8"))
    # reference/ZeroHour must be skipped by default
    assert [e["class"] for e in data["extra_decomp_classes"]] == []
    # Boilerplate methods filtered by default; only realMissingMethod remains
    assert data["summary"]["boilerplate_methods_filtered"] == 4
    base_mod = next(m for m in data["modules"] if m["class"] == "BaseBody")
    assert base_mod["engine_field_count"] == 1
    assert base_mod["missing_fields"] == []
    assert base_mod["missing_methods"] == ["realMissingMethod"]
    # ThinBody inherits BaseBody's field via C++ base class
    thin_mod = next(m for m in data["modules"] if m["class"] == "ThinBody")
    assert thin_mod["engine_field_count"] == 1
    md = out_md.read_text(encoding="utf-8")
    assert "SAGE boilerplate/slot methods filtered: **4**" in md

    # --include-boilerplate and --include-reference opt back in
    out_all = tmp_path / "out_all.json"
    assert dp.main([
        "--decomp", str(decomp),
        "--repo", str(repo),
        "--include-reference",
        "--include-boilerplate",
        "--out-json", str(out_all),
    ]) == 0
    data_all = json.loads(out_all.read_text(encoding="utf-8"))
    assert [e["class"] for e in data_all["extra_decomp_classes"]] == ["OverlordContain"]
    assert data_all["summary"]["boilerplate_methods_filtered"] == 0
    base_all = next(m for m in data_all["modules"] if m["class"] == "BaseBody")
    assert len(base_all["missing_methods"]) == 5
