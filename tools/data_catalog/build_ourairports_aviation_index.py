#!/usr/bin/env python3
"""Build a worldwide ORCAIR3 aviation catalog from OurAirports CSV exports.

OurAirports is a community-maintained, public-domain source. The generator
preserves that provenance and never labels its frequencies as officially
verified. ORCAIR3 stores both the published channel designator and the actual
RF carrier so 8.33 kHz channel assignments tune correctly.
"""

from __future__ import annotations

import argparse
import csv
import json
import math
import re
import unicodedata
from collections import Counter, defaultdict
from decimal import Decimal, InvalidOperation, ROUND_HALF_UP
from pathlib import Path

MIN_HZ = 118_000_000
MAX_HZ = 136_975_000

SERVICE_NAMES = {
    "TOWER": "TOWER",
    "GROUND": "GROUND",
    "APPROACH": "APPROACH",
    "DEPARTURE": "DEPARTURE",
    "CENTER": "CENTER",
    "CLEARANCE": "CLEARANCE",
    "ATIS": "ATIS",
    "WEATHER": "WEATHER",
    "CTAF": "CTAF",
    "UNICOM": "UNICOM",
    "EMERGENCY": "EMERGENCY",
    "AFIS": "AFIS",
    "FLIGHT_INFO": "FLIGHT_INFO",
    "FLIGHT_SERVICE": "FLIGHT_SERVICE",
    "RADIO": "RADIO",
    "OTHER": "OTHER",
}

CONTROLLED_SERVICES = {
    "TOWER", "GROUND", "APPROACH", "DEPARTURE", "CENTER", "CLEARANCE",
}
ADVISORY_SERVICES = {
    "CTAF", "UNICOM", "AFIS", "FLIGHT_INFO", "FLIGHT_SERVICE", "RADIO",
}


def ascii_text(value: str, limit: int) -> str:
    value = unicodedata.normalize("NFKD", value or "").encode("ascii", "ignore").decode("ascii")
    value = " ".join(value.replace("\t", " ").replace("\r", " ").replace("\n", " ").split())
    return value[:limit]


def e7(value: str, low: Decimal, high: Decimal) -> int:
    try:
        parsed = Decimal(value)
    except InvalidOperation as error:
        raise ValueError(f"invalid coordinate: {value}") from error
    if not low <= parsed <= high:
        raise ValueError(f"coordinate out of range: {value}")
    return int((parsed * 10_000_000).to_integral_value(rounding=ROUND_HALF_UP))


def channel_hz(value: str) -> int:
    try:
        parsed = Decimal(value)
    except InvalidOperation as error:
        raise ValueError(f"invalid MHz channel: {value}") from error
    result = int((parsed * 1_000_000).to_integral_value(rounding=ROUND_HALF_UP))
    if not MIN_HZ <= result <= MAX_HZ:
        raise ValueError(f"airband channel out of range: {value}")
    return result


def channel_to_carrier(channel: int) -> tuple[int, int]:
    """Return (carrier Hz, spacing Hz) for an ICAO 25/8.33 kHz channel designator.

    The 8.33 kHz channel names are spaced in 5 kHz display increments. Within
    each 25 kHz group, suffixes +005/+030 map to the base carrier, +010/+035
    map to +8.333 kHz, and +015/+040 map to +16.667 kHz. A channel on the
    25 kHz grid has the same carrier, but OurAirports does not publish its
    assigned spacing, so it is preserved with unknown spacing (0). Values that
    do not fit either published raster are also preserved with unknown spacing.
    """
    remainder = channel % 25_000
    base = channel - remainder
    if remainder == 0:
        # Carrier equals the channel number, but OurAirports does not publish
        # the assigned spacing. Preserve unknown rather than claiming 25 kHz.
        return channel, 0
    if remainder == 5_000:
        return base, 8_333
    if remainder == 10_000:
        return base + 8_333, 8_333
    if remainder == 15_000:
        return base + 16_667, 8_333
    return channel, 0


def service(raw_type: str, description: str) -> str:
    raw = ascii_text(raw_type, 48).upper()
    text = f"{raw} {ascii_text(description, 64).upper()}"
    tokens = set(re.findall(r"[A-Z0-9]+", text))

    # Prefer operational control functions when a record combines labels.
    if tokens & {"TWR", "TOWER", "MTWR"}:
        return "TOWER"
    if tokens & {"GND", "GROUND", "GRD", "GMC", "SMC", "GNDC"}:
        return "GROUND"
    if tokens & {"APP", "APCH", "APPR", "APPROACH", "TRACON", "TACC",
                  "ARR", "ARRIVAL", "DIRECTOR", "TCA", "TERMINAL"}:
        return "APPROACH"
    if tokens & {"DEP", "DEPT", "DEPARTURE"}:
        return "DEPARTURE"
    if tokens & {"ACC", "CTR", "CNTR", "CENTER", "CENTRE", "ARTC", "OCEANIC"}:
        return "CENTER"
    if tokens & {"CLD", "CLNC", "CLR", "CLRN", "CLRD", "DEL", "DELIVERY", "CLEARANCE"}:
        return "CLEARANCE"
    if tokens & {"ATIS", "DATIS"}:
        return "ATIS"
    if tokens & {"AWOS", "ASOS", "AWIB", "AWIS", "WXAS"}:
        return "WEATHER"
    if tokens & {"CTAF", "ATF", "MF", "TIBA", "TRAFFIC", "ADVISORY", "ADVSY"}:
        return "CTAF"
    if tokens & {"UNICOM", "UNIC", "UC", "MULTICOM"}:
        return "UNICOM"
    if "AFIS" in tokens:
        return "AFIS"
    if tokens & {"FIS", "FIC", "FIA", "INFO", "INFORMATION", "AIS"}:
        return "FLIGHT_INFO"
    if tokens & {"FSS", "RCO", "RFSS"}:
        return "FLIGHT_SERVICE"
    if tokens & {"RDO", "RADIO"} or raw.startswith("A/G"):
        return "RADIO"
    if tokens & {"EMERG", "EMERGENCY", "GUARD"}:
        return "EMERGENCY"
    return "OTHER"


def distance_nm(lat1: float, lon1: float, lat2: float, lon2: float) -> float:
    r = 3440.065
    p1, p2 = math.radians(lat1), math.radians(lat2)
    dp = math.radians(lat2 - lat1)
    dl = math.radians(lon2 - lon1)
    a = math.sin(dp / 2) ** 2 + math.cos(p1) * math.cos(p2) * math.sin(dl / 2) ** 2
    return 2 * r * math.asin(math.sqrt(min(1.0, max(0.0, a))))


def load_airports(path: Path) -> dict[str, dict[str, str]]:
    with path.open(encoding="utf-8", newline="") as stream:
        rows = list(csv.DictReader(stream))
    required = {"ident", "name", "latitude_deg", "longitude_deg", "iso_country", "iso_region"}
    if not rows or not required <= set(rows[0]):
        raise ValueError(f"airports.csv missing columns: {sorted(required)}")
    return {row["ident"]: row for row in rows if row.get("ident")}


def build(args: argparse.Namespace) -> tuple[int, dict[str, object]]:
    airports = load_airports(args.airports)
    countries = {item.upper() for item in args.country}
    regions = {item.upper() for item in args.region}
    center = None
    if (args.center_lat is None) != (args.center_lon is None):
        raise ValueError("--center-lat and --center-lon must be provided together")
    if args.center_lat is not None:
        if not -90 <= args.center_lat <= 90 or not -180 <= args.center_lon <= 180:
            raise ValueError("center coordinate out of range")
        center = (args.center_lat, args.center_lon)

    required = {"airport_ident", "type", "description", "frequency_mhz"}
    records: list[tuple[float, tuple[str, ...]]] = []
    service_counts: Counter[str] = Counter()
    service_airports: dict[str, set[str]] = defaultdict(set)
    country_airports: dict[str, set[str]] = defaultdict(set)
    country_service_airports: dict[str, dict[str, set[str]]] = defaultdict(
        lambda: defaultdict(set))
    country_record_counts: Counter[str] = Counter()
    channel_spacing_counts: Counter[str] = Counter()
    seen_records: set[tuple[str, ...]] = set()
    skipped_duplicates = 0
    skipped_unmatched = 0
    skipped_invalid = 0

    with args.frequencies.open(encoding="utf-8", newline="") as stream:
        reader = csv.DictReader(stream)
        if not reader.fieldnames or not required <= set(reader.fieldnames):
            raise ValueError(f"airport-frequencies.csv missing columns: {sorted(required)}")
        for row in reader:
            airport = airports.get(row.get("airport_ident", ""))
            if not airport:
                skipped_unmatched += 1
                continue
            country = airport.get("iso_country", "").upper()
            region = airport.get("iso_region", "").upper()
            if countries and country not in countries:
                continue
            if regions and region not in regions:
                continue
            try:
                channel = channel_hz(row["frequency_mhz"])
                lat = float(airport["latitude_deg"])
                lon = float(airport["longitude_deg"])
                latitude_e7 = e7(airport["latitude_deg"], Decimal("-90"), Decimal("90"))
                longitude_e7 = e7(airport["longitude_deg"], Decimal("-180"), Decimal("180"))
            except (ValueError, KeyError):
                skipped_invalid += 1
                continue
            carrier, spacing = channel_to_carrier(channel)
            if not MIN_HZ <= carrier <= MAX_HZ:
                skipped_invalid += 1
                continue
            distance = distance_nm(center[0], center[1], lat, lon) if center else 0.0
            if center and args.radius_nm is not None and distance > args.radius_nm:
                continue
            ident = ascii_text(airport.get("ident", ""), 8)
            airport_name = ascii_text(airport.get("name", ""), 47)
            description = ascii_text(row.get("description", ""), 38)
            service_name = service(row.get("type", ""), description)
            label_detail = description or SERVICE_NAMES[service_name]
            label = ascii_text(f"{ident} {label_detail}".strip(), 39)
            fields = (
                "COM", str(latitude_e7), str(longitude_e7), str(carrier), str(channel),
                str(spacing), service_name, ascii_text(country, 2), ident, airport_name,
                "", "COMMUNITY", "OURAIRPORTS", label,
            )
            if fields in seen_records:
                skipped_duplicates += 1
                continue
            seen_records.add(fields)
            records.append((distance, fields))

    records.sort(key=lambda item: (item[0], item[1][7], item[1][8],
                                   int(item[1][4]), item[1][13]))
    if args.max_records is not None:
        records = records[: args.max_records]
    if not records:
        raise ValueError("no civil VHF communication records matched the requested filters")

    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("w", encoding="ascii", newline="\n") as stream:
        stream.write("ORCAIR3\n")
        for _, fields in records:
            stream.write("\t".join(fields) + "\n")

    for _, fields in records:
        spacing, service_name, country, ident = fields[5:9]
        service_counts[service_name] += 1
        service_airports[service_name].add(ident)
        country_airports[country].add(ident)
        country_service_airports[country][service_name].add(ident)
        country_record_counts[country] += 1
        channel_spacing_counts[spacing if spacing != "0" else "UNKNOWN"] += 1

    source_country_counts = Counter(row["iso_country"].upper() for row in airports.values()
                                    if row.get("iso_country"))
    all_airports = set().union(*(ids for ids in service_airports.values()))
    controlled_airports = set().union(*(service_airports[s] for s in CONTROLLED_SERVICES
                                         if service_airports.get(s)))
    country_summary = []
    for country, service_map in country_service_airports.items():
        controlled_ids = set().union(*(service_map[s] for s in CONTROLLED_SERVICES
                                       if service_map.get(s)))
        country_summary.append({
            "country": country,
            "frequency_records": country_record_counts[country],
            "airports_with_any_vhf": len(country_airports[country]),
            "airports_with_controlled_service": len(controlled_ids),
        })
    country_summary.sort(key=lambda item: (-item["airports_with_controlled_service"],
                                           -item["frequency_records"], item["country"]))
    report: dict[str, object] = {
        "schema": "ORCAIR3",
        "airport_rows": len(airports),
        "frequency_records_in_catalog": len(records),
        "unique_airports_with_any_vhf": len(all_airports),
        "unique_airports_with_controlled_service": len(controlled_airports),
        "countries_with_vhf": len(country_airports),
        "countries_with_controlled_service": sum(
            1 for item in country_summary if item["airports_with_controlled_service"]),
        "controlled_services": sorted(CONTROLLED_SERVICES),
        "frequency_records_by_service": dict(sorted(service_counts.items())),
        "unique_airports_by_service": {key: len(value) for key, value in sorted(service_airports.items())},
        "channel_spacing_records": dict(sorted(channel_spacing_counts.items())),
        "country_summary": country_summary,
        "countries_without_controlled_service": [
            item["country"] for item in country_summary
            if item["airports_with_controlled_service"] == 0
        ],
        "source_airports_by_country": dict(sorted(source_country_counts.items())),
        "countries_without_vhf": sorted(source_country_counts.keys() - country_airports.keys())
        if not (countries or regions or center or args.max_records is not None) else [],
        "duplicate_frequency_rows": skipped_duplicates,
        "unmatched_frequency_rows": skipped_unmatched,
        "invalid_or_out_of_band_rows": skipped_invalid,
        "runtime_bytes": args.output.stat().st_size,
    }
    if args.report_json:
        args.report_json.parent.mkdir(parents=True, exist_ok=True)
        args.report_json.write_text(json.dumps(report, ensure_ascii=True, indent=2) + "\n",
                                    encoding="utf-8")
    return len(records), report


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--airports", type=Path, required=True)
    parser.add_argument("--frequencies", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--report-json", type=Path)
    parser.add_argument("--country", action="append", default=[], help="ISO country code; repeatable")
    parser.add_argument("--region", action="append", default=[], help="OurAirports ISO region; repeatable")
    parser.add_argument("--center-lat", type=float)
    parser.add_argument("--center-lon", type=float)
    parser.add_argument("--radius-nm", type=float)
    parser.add_argument("--max-records", type=int)
    args = parser.parse_args()
    count, report = build(args)
    print(f"wrote {count} ORCAIR3 records to {args.output} ({report['runtime_bytes']} bytes)")
    print(f"airports with any VHF: {report['unique_airports_with_any_vhf']}; "
          f"controlled-service airports: {report['unique_airports_with_controlled_service']}; "
          f"countries: {report['countries_with_vhf']}")


if __name__ == "__main__":
    main()
