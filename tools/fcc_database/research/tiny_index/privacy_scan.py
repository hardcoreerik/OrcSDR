"""Privacy filter for FCC ULS EN records and strict output scanner for derived static shards."""
import json
import re
import sys
from pathlib import Path

ALLOWED_APPLICANT_TYPES = frozenset({'C', 'G', 'L', 'P', 'U', 'F', 'D', 'E', 'H', 'N', 'O'})
ORG_TOKENS = frozenset({
    'COUNTY', 'CITY', 'STATE', 'TOWN', 'VILLAGE', 'BOROUGH', 'DISTRICT', 'DEPT', 'DEPARTMENT',
    'POLICE', 'FIRE', 'SHERIFF', 'AUTHORITY', 'COMMISSION', 'BOARD', 'SCHOOL', 'UNIV',
    'UNIVERSITY', 'COLLEGE', 'HOSPITAL', 'CLINIC', 'CORP', 'CORPORATION', 'INC', 'INCORPORATED',
    'LLC', 'LLP', 'LTD', 'LIMITED', 'CO', 'COMPANY', 'ASSOC', 'ASSOCIATION', 'SERVICES',
    'SERVICE', 'SYSTEMS', 'COMM', 'COMMUNICATIONS', 'RADIO', 'ELECTRIC', 'POWER', 'WATER',
    'TRANSIT', 'RAIL', 'RAILROAD', 'RAILWAY', 'AIRPORT', 'PORT', 'CHURCH', 'CLUB', 'FARM',
    'FARMS', 'RANCH', 'BANK', 'HOTEL', 'MEDICAL', 'AMBULANCE', 'RESCUE', 'EMERGENCY',
    'MUNICIPAL', 'TOWNSHIP', 'PARISH', 'TRIBE', 'NATION', 'PUBLIC', 'FEDERAL', 'UNITED',
    'NATIONAL', 'REGIONAL', 'METRO', 'LOCAL', 'UNION', 'FOUNDATION', 'INSTITUTE', 'CENTER',
    'GROUP', 'ENTERPRISES', 'INDUSTRIES', 'HOLDINGS', 'PARTNERS', 'CONSTRUCTION', 'TRANSPORT',
    'TRANSPORTATION', 'TRUCKING', 'SECURITY', 'ALARM', 'TAXI', 'TOWING', 'PARK', 'MANAGEMENT',
    'BROADCASTING', 'TELECOM', 'WIRELESS', 'NETWORK', 'SOLUTIONS', 'TECH', 'TECHNOLOGY',
    'SUPPLY', 'MANUFACTURING', 'OIL', 'GAS', 'ENERGY', 'MINING', 'TIMBER', 'LUMBER', 'FOODS',
    'MOTORS', 'EQUIPMENT', 'WASTE', 'CONCRETE', 'STEEL', 'PIPELINE', 'UTILITY', 'UTILITIES',
    'COOPERATIVE', 'CO-OP', 'COOP', 'CORRECTION', 'CORRECTIONS', 'COURT', 'HOUSING',
    'HIGHWAY', 'FOREST', 'HEALTH', 'SAFETY', 'DISPATCH', '911', 'EMS', 'GOV', 'GOVERNMENT',
    'OFFICE', 'BUREAU', 'DIVISION', 'AGENCY', 'MINISTRY', 'COMMAND', 'PATROL', 'GUARD',
    'SOCIETY', 'TRUSTEES', 'CEMETERY', 'GOLF', 'RESORT', 'CASINO', 'MUSEUM', 'LIBRARY',
    'THEATER', 'THEATRE', 'REALTY', 'PROPERTIES', 'DEVELOPMENT', 'BUILDERS', 'CONTRACTORS',
    'ENGINEERING', 'ARCHITECTS', 'LOGISTICS', 'DISTRIBUTION', 'WAREHOUSE', 'TERMINAL',
    'AVIATION', 'AIRLINES', 'MARINE', 'SHIPPING', 'DREDGING', 'PAVING', 'ROOFING',
    'PLUMBING', 'HEATING', 'COOLING', 'MECHANICAL', 'CHEMICAL', 'PHARMACEUTICAL', 'LABS',
    'LABORATORY', 'LABORATORIES', 'RESEARCH', 'INSURANCE', 'FINANCIAL', 'CREDIT', 'SAVINGS',
    'BAKERY', 'DAIRY', 'RANCHES', 'ORCHARD', 'ORCHARDS', 'VINEYARD', 'WINERY', 'BREWERY',
    'REFINING', 'PETROLEUM', 'PROPANE', 'SOLAR', 'WIND', 'HYDRO', 'SANITATION', 'SEWER',
    'IRRIGATION', 'DRAINAGE', 'FLOOD', 'CONSERVATION', 'WILDLIFE', 'FISHERIES', 'PARKS',
    'RECREATION', 'STADIUM', 'ARENA', 'CONVENTION', 'FAIR', 'EXPO', 'ZOO', 'AQUARIUM',
    'ACADEMY', 'SEMINARY', 'DIOCESE', 'ARCHDIOCESE', 'SYNAGOGUE', 'TEMPLE', 'MOSQUE',
    'MINISTRIES', 'CHARITIES', 'VOLUNTEER', 'AUXILIARY', 'SQUAD', 'BRIGADE', 'CORPS',
    'POST', 'LODGE', 'CHAPTER', 'COUNCIL', 'CONFERENCE', 'ALLIANCE', 'COALITION',
    'FEDERATION', 'LEAGUE', 'GUILDS', 'GUILD', 'EXCHANGE', 'MARKET', 'MARKETS', 'STORE',
    'STORES', 'SHOPS', 'MALL', 'PLAZA', 'TOWER', 'TOWERS', 'INN', 'SUITES', 'MOTEL',
    'HOSPICE', 'NURSING', 'REHAB', 'REHABILITATION', 'SURGERY', 'DENTAL', 'PHARMACY',
    'PEST', 'LAWN', 'LANDSCAPE', 'LANDSCAPING', 'TREE', 'NURSERY', 'GREENHOUSE',
    'RENTAL', 'RENTALS', 'LEASING', 'SALES', 'AUTO', 'AUTOMOTIVE', 'DEALERSHIP',
    'GARAGE', 'BODY', 'TIRE', 'TIRES', 'PARTS', 'HARDWARE', 'TOOLS', 'MACHINE',
    'WELDING', 'FABRICATION', 'FOUNDRY', 'MILL', 'MILLS', 'PAPER', 'PACKAGING',
    'PRINTING', 'PUBLISHING', 'MEDIA', 'NEWS', 'TELEVISION', 'CABLE', 'SATELLITE',
    'DATA', 'COMPUTER', 'SOFTWARE', 'ELECTRONICS', 'INSTRUMENTS', 'CONTROLS', 'AUTOMATION',
    'PC', 'PA', 'PLLC', 'LP', 'LLLP', 'NA', 'FSB', 'DBA',
})

PERSON_NAME_RE = re.compile(
    r'(?:\bSOLE\s+PROPRIETOR\b|\bESTATE\s+OF\b|\b(?:REVOCABLE|LIVING|FAMILY)\s+TRUST\b|'
    r'\b(?:MR|MRS|MS|DR)\.\s|,\s*(?:JR|SR|II|III|IV)\.?$|\bD/?B/?A\b)',
    re.IGNORECASE,
)
LAST_FIRST_RE = re.compile(r'^[A-Z][A-Z\'-]+,\s+[A-Z][A-Z.\'\s-]+$')

# Output scanner patterns
PROHIBITED_KEYS = frozenset({
    'street', 'street_address', 'address', 'phone', 'fax', 'email', 'frn',
    'first_name', 'last_name', 'contact', 'contact_name', 'lat', 'lon',
    'latitude', 'longitude', 'zip', 'zip_code', 'po_box', 'licensee_id',
})
EMAIL_RE = re.compile(r'[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}')
PHONE_RE = re.compile(r'(?<!\d)(?:\+?1[-.\s]?)?\(?\d{3}\)?[-.\s]\d{3}[-.\s]\d{4}(?!\d)')
STREET_RE = re.compile(
    r'\b\d{1,6}\s+(?!CENTER\b)[A-Z0-9.\s]{2,30}\s+(?:'
    r'STREET|AVE|AVENUE|RD|ROAD|DR|DRIVE|BLVD|BOULEVARD|'
    r'LN|LANE|CT|COURT(?!\s+HOUSE)|WAY|HWY|HIGHWAY|PKWY|PARKWAY|CIR|CIRCLE|TRL|TRAIL|PL|PLACE|'
    r'ST\.?(?=\s*(?:$|,|\d|CONDO|CONDOMINIUM|ASSOC|ASSOCIATES|INVESTORS|PROPERTY|HOLDINGS|OPCO|LLC|INC|CORP))'
    r')\b',
    re.IGNORECASE,
)
PO_BOX_RE = re.compile(r'\bP\.?\s*O\.?\s*BOX\s+\d+\b', re.IGNORECASE)
FRN_RE = re.compile(r'(?<!\d)00\d{8}(?!\d)')
LATLON_RE = re.compile(r'(?<!\d)-?(?:1[0-7]\d|[1-8]?\d)\.\d{5,}(?!\d)')
PII_PROSE_RE = re.compile(r'\b(?:SOLE\s+PROPRIETOR|ESTATE\s+OF|(?:MR|MRS|MS|DR)\.\s)', re.IGNORECASE)


class PrivacyViolationError(RuntimeError):
    """Raised when an output artifact contains prohibited PII or coordinate patterns."""


def is_public_entity(entity_type, applicant_type_code, applicant_type_other,
                     entity_name, first_name, last_name):
    """Return True iff the EN row represents a non-individual public/corporate entity."""
    if (entity_type or '').strip() != 'L':
        return False
    atc = (applicant_type_code or '').strip().upper()
    if atc not in ALLOWED_APPLICANT_TYPES:
        return False
    if atc == 'O':
        ato = (applicant_type_other or '').strip().upper()
        if not ato or any(w in ato for w in ('SOLE PROPRIETOR', 'INDIVIDUAL', 'PERSON', 'TRUST', 'ESTATE')):
            return False
    if (first_name or '').strip() or (last_name or '').strip():
        return False
    name = (entity_name or '').strip()
    if not name:
        return False
    if PERSON_NAME_RE.search(name):
        return False
    if LAST_FIRST_RE.match(name):
        tokens = set(re.findall(r'[A-Z0-9-]+', name.upper()))
        if not (tokens & ORG_TOKENS):
            return False
    # Reject entity names where filer stuffed an email, phone, street/PO-Box address, or FRN
    if (EMAIL_RE.search(name) or PHONE_RE.search(name) or PO_BOX_RE.search(name)
            or FRN_RE.search(name) or LATLON_RE.search(name) or STREET_RE.search(name)):
        return False
    return True


def _scan_string(val, path_ctx, allow_hex_and_urls=False):
    findings = []
    if allow_hex_and_urls:
        if re.fullmatch(r'[0-9a-f]{64}', val):
            return findings
        if re.fullmatch(r'\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}(?:\.\d+)?(?:\+00:00|Z)', val):
            return findings
        if val.startswith(('http://', 'https://', 'F:\\', 'F:/')):
            return findings
    if EMAIL_RE.search(val):
        findings.append(f'{path_ctx}: email pattern in {val!r}')
    if PHONE_RE.search(val):
        findings.append(f'{path_ctx}: phone pattern in {val!r}')
    if STREET_RE.search(val):
        findings.append(f'{path_ctx}: street address pattern in {val!r}')
    if PO_BOX_RE.search(val):
        findings.append(f'{path_ctx}: PO Box pattern in {val!r}')
    if FRN_RE.search(val):
        findings.append(f'{path_ctx}: FRN-like 10-digit pattern in {val!r}')
    if LATLON_RE.search(val):
        findings.append(f'{path_ctx}: decimal coordinate pattern in {val!r}')
    if PII_PROSE_RE.search(val):
        findings.append(f'{path_ctx}: personal-name indicator in {val!r}')
    return findings


def _walk_json(obj, path_ctx, allow_hex_and_urls=False):
    findings = []
    if isinstance(obj, dict):
        for k, v in obj.items():
            kl = str(k).lower()
            if kl in PROHIBITED_KEYS:
                findings.append(f'{path_ctx}.{k}: prohibited key')
            if isinstance(v, str):
                findings.extend(_scan_string(v, f'{path_ctx}.{k}', allow_hex_and_urls))
            else:
                findings.extend(_walk_json(v, f'{path_ctx}.{k}', allow_hex_and_urls))
    elif isinstance(obj, list):
        for i, item in enumerate(obj):
            if isinstance(item, str):
                findings.extend(_scan_string(item, f'{path_ctx}[{i}]', allow_hex_and_urls))
            else:
                findings.extend(_walk_json(item, f'{path_ctx}[{i}]', allow_hex_and_urls))
    return findings


def scan_json_file(path):
    """Scan one JSON file for prohibited keys and PII patterns. Returns list of violations."""
    p = Path(path)
    data = json.loads(p.read_text(encoding='utf-8'))
    allow = p.name == 'metadata.json'
    return _walk_json(data, p.name, allow_hex_and_urls=allow)


def scan_output_dir(out_dir):
    """Scan all JSON files under out_dir. Raises PrivacyViolationError on any finding."""
    root = Path(out_dir)
    all_findings = []
    files = sorted(root.rglob('*.json'))
    if not files:
        raise PrivacyViolationError(f'No JSON files found under {root}')
    for fp in files:
        all_findings.extend(scan_json_file(fp))
    if all_findings:
        preview = '\n'.join(all_findings[:25])
        raise PrivacyViolationError(f'Privacy scan failed with {len(all_findings)} violation(s):\n{preview}')
    return len(files)


def main():
    if len(sys.argv) < 2:
        sys.exit('Usage: python privacy_scan.py <dir_or_file> [...]')
    total = 0
    for target in sys.argv[1:]:
        p = Path(target)
        if p.is_dir():
            total += scan_output_dir(p)
        else:
            findings = scan_json_file(p)
            if findings:
                raise PrivacyViolationError('\n'.join(findings[:25]))
            total += 1
    print(f'PRIVACY_SCAN_OK files={total} violations=0')


if __name__ == '__main__':
    main()
