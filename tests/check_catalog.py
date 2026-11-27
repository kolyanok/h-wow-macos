#!/usr/bin/env python3
"""Check bilingual coverage and preserve the original gameplay/provenance data."""

import hashlib
import json
import re
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
CATALOG = ROOT / "resources" / "TeleportLocations.json"
EN_FIELDS = {
    "nameEn", "categoryEn", "mapNameEn", "descriptionEn", "routeEn",
    "unavailableReasonEn",
}
ORIGINAL_RECORDS_SHA256 = "7fce3ba55e97fac767418333d69e859104a83e8ef2ed139d86298f3f8ed47c4e"


def main():
    catalog = json.loads(CATALOG.read_text(encoding="utf-8"))
    assert catalog["schemaVersion"] == 1
    records = catalog["locations"]
    assert len(records) == 99
    assert len({item["id"] for item in records}) == len(records)
    assert sum("forever" in item.get("clientFamilies", ["forever"]) for item in records) == 31
    assert sum("midnight" in item.get("clientFamilies", []) for item in records) == 68

    for item in records:
        required = {"nameEn", "categoryEn", "mapNameEn", "descriptionEn"}
        if item.get("route"):
            required.add("routeEn")
        if item.get("unavailableReason"):
            required.add("unavailableReasonEn")
        for key in required:
            value = item.get(key)
            assert isinstance(value, str) and value.strip(), (item["id"], key)
        for key in EN_FIELDS & item.keys():
            assert not re.search(r"[А-Яа-яЁё]", item[key]), (item["id"], key)

    original = [{key: value for key, value in item.items() if key not in EN_FIELDS}
                for item in records]
    encoded = json.dumps(original, sort_keys=True, separators=(",", ":"),
                         ensure_ascii=False).encode("utf-8")
    assert hashlib.sha256(encoded).hexdigest() == ORIGINAL_RECORDS_SHA256, \
        "Original IDs, coordinates, maps, families or provenance changed"
    assert any("Ironforge" in item["nameEn"] for item in records)
    assert any("Orgrimmar" in item["nameEn"] for item in records)
    assert any("Dornogal" in item["nameEn"] for item in records)
    print("All 99 catalog records have English text; original gameplay data is unchanged.")


if __name__ == "__main__":
    main()
