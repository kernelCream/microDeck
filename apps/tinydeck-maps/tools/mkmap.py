#!/usr/bin/env python3
"""Builds a TinyDeck Maps pack for a city from OpenStreetMap: vector tiles, a search index, info.

    tools/mkmap.py atlanta                         a city from the list (tools/mkmap.py --list)
    tools/mkmap.py --name Asheville --center 35.595,-82.551 --radius 12
    tools/mkmap.py atlanta --radius 25 --buildings
    tools/mkmap.py georgia                         a whole state (tools/mkmap.py --list has them too)

The OSM data comes from Geofabrik (the state, province or country extracts that cover the city are
downloaded once into microDeck/data/osm). The pack goes to release/sdcard/maps/<Name>/ (map.tdm,
names.dat, words.idx, info.txt); send it to the card with Home's tools/push.py. The format is in
shared/mapfmt.h. Map data (c) OpenStreetMap contributors, ODbL.

Needs pyosmium, shapely and numpy (pip install -r requirements.txt at the top of microDeck).
"""
import argparse, bisect, datetime, json, math, multiprocessing, os, pickle, re, struct, sys, time, unicodedata, urllib.request
import numpy as np
import osmium
import shapely
from osmium import filter as OF

HERE = os.path.dirname(os.path.abspath(__file__))
APP = os.path.dirname(HERE)
DATA = os.path.normpath(os.path.join(APP, '..', '..', 'data', 'osm'))
INDEX_URL = 'https://download.geofabrik.de/index-v1.json'

# ---------------------------------------------------------------- cities
# name: (lat, lon, radius km)
CITIES = {
    'atlanta': ('Atlanta', 33.7490, -84.3880, 18),
    'new-york': ('New York', 40.7380, -73.9700, 16),
    'los-angeles': ('Los Angeles', 34.0400, -118.3000, 22),
    'chicago': ('Chicago', 41.8781, -87.6750, 18),
    'houston': ('Houston', 29.7604, -95.3698, 20),
    'phoenix': ('Phoenix', 33.4800, -112.0740, 20),
    'philadelphia': ('Philadelphia', 39.9526, -75.1652, 14),
    'san-antonio': ('San Antonio', 29.4241, -98.4936, 18),
    'san-diego': ('San Diego', 32.7900, -117.1611, 16),
    'dallas': ('Dallas', 32.7900, -96.8000, 18),
    'austin': ('Austin', 30.2900, -97.7431, 15),
    'san-francisco': ('San Francisco', 37.7749, -122.4194, 12),
    'seattle': ('Seattle', 47.6200, -122.3321, 14),
    'denver': ('Denver', 39.7392, -104.9903, 16),
    'washington': ('Washington', 38.9072, -77.0369, 14),
    'boston': ('Boston', 42.3601, -71.0700, 13),
    'nashville': ('Nashville', 36.1627, -86.7816, 16),
    'miami': ('Miami', 25.7900, -80.2200, 16),
    'orlando': ('Orlando', 28.5384, -81.3789, 16),
    'tampa': ('Tampa', 27.9506, -82.4572, 16),
    'charlotte': ('Charlotte', 35.2271, -80.8431, 16),
    'raleigh': ('Raleigh', 35.7796, -78.6382, 14),
    'new-orleans': ('New Orleans', 29.9600, -90.0715, 12),
    'las-vegas': ('Las Vegas', 36.1400, -115.1700, 16),
    'portland': ('Portland', 45.5152, -122.6784, 14),
    'minneapolis': ('Minneapolis', 44.9600, -93.2300, 15),
    'detroit': ('Detroit', 42.3600, -83.0800, 16),
    'st-louis': ('St. Louis', 38.6270, -90.2500, 14),
    'kansas-city': ('Kansas City', 39.0997, -94.5786, 15),
    'salt-lake-city': ('Salt Lake City', 40.7300, -111.8910, 14),
    'pittsburgh': ('Pittsburgh', 40.4406, -79.9959, 12),
    'baltimore': ('Baltimore', 39.2904, -76.6122, 12),
    'savannah': ('Savannah', 32.0500, -81.0912, 10),
    'birmingham': ('Birmingham', 33.5186, -86.8104, 14),
    'charleston': ('Charleston', 32.7900, -79.9500, 12),
    'jacksonville': ('Jacksonville', 30.3322, -81.6557, 18),
    'columbus': ('Columbus', 39.9612, -82.9988, 15),
    'indianapolis': ('Indianapolis', 39.7684, -86.1581, 15),
    'cincinnati': ('Cincinnati', 39.1200, -84.5120, 13),
    'cleveland': ('Cleveland', 41.4800, -81.6944, 14),
    'milwaukee': ('Milwaukee', 43.0389, -87.9365, 13),
    'memphis': ('Memphis', 35.1300, -90.0000, 15),
    'louisville': ('Louisville', 38.2300, -85.7585, 15),
    'oklahoma-city': ('Oklahoma City', 35.4676, -97.5164, 16),
    'albuquerque': ('Albuquerque', 35.0844, -106.6504, 14),
    'sacramento': ('Sacramento', 38.5816, -121.4944, 14),
    'honolulu': ('Honolulu', 21.3069, -157.8583, 12),
    'anchorage': ('Anchorage', 61.2000, -149.8500, 14),
    'toronto': ('Toronto', 43.6800, -79.3832, 18),
    'montreal': ('Montreal', 45.5200, -73.6000, 15),
    'vancouver': ('Vancouver', 49.2600, -123.1207, 14),
    'calgary': ('Calgary', 51.0447, -114.0719, 16),
    'edmonton': ('Edmonton', 53.5461, -113.4938, 15),
    'ottawa': ('Ottawa', 45.4000, -75.6972, 14),
    'quebec': ('Quebec City', 46.8139, -71.2500, 12),
    'winnipeg': ('Winnipeg', 49.8951, -97.1384, 14),
    'halifax': ('Halifax', 44.6488, -63.5752, 10),
    'mexico-city': ('Mexico City', 19.4100, -99.1500, 18),
    'guadalajara': ('Guadalajara', 20.6597, -103.3496, 15),
    'monterrey': ('Monterrey', 25.6866, -100.3161, 15),
    'tijuana': ('Tijuana', 32.5149, -117.0382, 12),
    'cancun': ('Cancun', 21.1400, -86.8515, 12),
    'puerto-vallarta': ('Puerto Vallarta', 20.6534, -105.2253, 10),
    'san-juan': ('San Juan', 18.4300, -66.0600, 12),
    'havana': ('Havana', 23.1136, -82.3666, 12),
}

# ---------------------------------------------------------------- classes (shared/mapfmt.h)
A_INDUSTRIAL, A_COMMERCIAL, A_CAMPUS, A_HOSPITAL, A_AIRPORT, A_CEMETERY, A_GRASS, A_PARK, A_FOREST, A_PITCH, A_WATER, A_APRON, A_BUILDING = range(1, 14)
L_STREAM, L_RIVER, L_RUNWAY, L_PATH, L_SERVICE, L_MINOR, L_RAIL, L_SUBWAY, L_TERTIARY, L_SECONDARY, L_PRIMARY, L_LINK, L_TRUNK, L_MOTORWAY, L_TRAIL = range(32, 47)
P_CITY, P_TOWN, P_SUBURB, P_NEIGHBOURHOOD, P_AIRPORT, P_STATION, P_PARK, P_WATER, P_CAMPUS, P_POI, P_TRAIL, P_CAMP = range(64, 76)
K_STREET, K_PLACE, K_PARK, K_WATER, K_POI, K_STATION, K_AIRPORT, K_CAMPUS, K_TRAIL, K_CAMP = range(10)
FL_BRIDGE, FL_TUNNEL, FL_NAMED = 1, 2, 4

# The levels: (tile zoom, the display zoom it is drawn from). Each is drawn until the next takes over,
# so its tiles are 256 px or more across on screen (never more than 3 x 2 of them cover the CYD), and
# the detailed levels start at their own zoom so a view never pulls in much more than it shows.
LEVELS = [(9, 0), (11, 11), (13, 13), (14, 14), (15, 15), (16, 16)]
# a whole state zooms out further (the CYD then fits it to the screen): two coarser levels go first
REGION_LEVELS = [(7, 0), (8, 8), (9, 9)] + LEVELS[1:]
# whole regions (a Geofabrik extract): name on the deck, Geofabrik id, where it opens (lat, lon, zoom)
REGIONS = {
    'georgia': ('Georgia', 'us/georgia', 33.7490, -84.3880, 9),
}
# the display zoom each kind of line, area and name appears from (shared/mapstyle.h draws them so)
LINE_ZOOM = {L_MOTORWAY: 0, L_TRUNK: 0, L_PRIMARY: 0, L_RIVER: 0, L_SECONDARY: 11, L_RAIL: 11, L_SUBWAY: 11,
             L_RUNWAY: 11, L_TERTIARY: 13, L_LINK: 13, L_MINOR: 14, L_STREAM: 14, L_SERVICE: 16, L_PATH: 16, L_TRAIL: 12}
AREA_ZOOM = {A_WATER: 0, A_PARK: 0, A_AIRPORT: 0, A_FOREST: 11, A_APRON: 11, A_CEMETERY: 11, A_CAMPUS: 11,
             A_HOSPITAL: 11, A_INDUSTRIAL: 11, A_GRASS: 15, A_PITCH: 15, A_COMMERCIAL: 15, A_BUILDING: 16}
LABEL_ZOOM = {L_MOTORWAY: 11, L_TRUNK: 11, L_PRIMARY: 13.5, L_SECONDARY: 14.2, L_TERTIARY: 15, L_MINOR: 15.6, L_RIVER: 13,
              L_SERVICE: 17, L_PATH: 17, L_TRAIL: 15}
PLACE_ZOOM = {P_CITY: 0, P_TOWN: 0, P_SUBURB: 12, P_NEIGHBOURHOOD: 13.5}


def poi_zoom(r):
    """the zoom a point of interest of rank r shows from (shared/maprender.h point_shows)"""
    return 15.2 if r <= 8 else 16.2 if r <= 11 else 17.2


def marker_zoom(c, r):
    """the zoom a trail's or a camp's marker shows from (shared/maprender.h point_shows)"""
    if c == P_CAMP:
        return 12
    return 12 if r <= 4 else 13 if r <= 6 else 14


MAX_TILE = 24000
MAX_STR = 600
MARGIN = 96                       # tile units of geometry kept outside each tile (thick lines, caps)

ROADS = {'motorway': L_MOTORWAY, 'trunk': L_TRUNK, 'motorway_link': L_LINK, 'trunk_link': L_LINK,
         'primary': L_PRIMARY, 'primary_link': L_PRIMARY, 'secondary': L_SECONDARY, 'secondary_link': L_SECONDARY,
         'tertiary': L_TERTIARY, 'tertiary_link': L_TERTIARY, 'residential': L_MINOR, 'unclassified': L_MINOR,
         'living_street': L_MINOR, 'road': L_MINOR, 'service': L_SERVICE, 'pedestrian': L_PATH, 'footway': L_PATH,
         'path': L_PATH, 'cycleway': L_PATH, 'steps': L_PATH, 'track': L_PATH, 'bridleway': L_PATH}
STREET_IMPORTANCE = {L_MOTORWAY: 175, L_TRUNK: 168, L_PRIMARY: 160, L_SECONDARY: 150, L_TERTIARY: 140, L_MINOR: 120,
                     L_LINK: 95, L_SERVICE: 70, L_PATH: 90}

# ---------------------------------------------------------------- names
SUFFIX = {'street': 'St', 'avenue': 'Ave', 'road': 'Rd', 'boulevard': 'Blvd', 'drive': 'Dr', 'lane': 'Ln',
          'place': 'Pl', 'court': 'Ct', 'parkway': 'Pkwy', 'highway': 'Hwy', 'circle': 'Cir', 'terrace': 'Ter',
          'trail': 'Trl', 'square': 'Sq', 'expressway': 'Expy', 'freeway': 'Fwy', 'crossing': 'Xing',
          'alley': 'Aly', 'point': 'Pt', 'heights': 'Hts', 'plaza': 'Plz', 'turnpike': 'Tpke'}
DIRS = {'northeast': 'NE', 'northwest': 'NW', 'southeast': 'SE', 'southwest': 'SW'}
DIR1 = {'north': 'N', 'south': 'S', 'east': 'E', 'west': 'W'}


def latin1(s):
    """The name in Latin-1 (what the fonts hold): accents kept, other scripts folded or dropped."""
    out = []
    for ch in s:
        if ord(ch) < 256:
            out.append(ch)
            continue
        if ch in '‘’':
            out.append("'")
            continue
        if ch in '“”':
            out.append('"')
            continue
        if ch in '–—':
            out.append('-')
            continue
        d = unicodedata.normalize('NFKD', ch)
        out.append(''.join(c for c in d if ord(c) < 256 and not unicodedata.combining(c)))
    return re.sub(r'\s+', ' ', ''.join(out)).strip()


def short_street(name):
    """Peachtree Street Northeast -> Peachtree St NE (English street types, at the end only)."""
    w = name.split(' ')
    if len(w) < 2:
        return name
    i = len(w) - 1
    if w[i].lower() in DIRS:
        w[i] = DIRS[w[i].lower()]
        i -= 1
    elif w[i].lower() in DIR1 and len(w) >= 3 and w[i - 1].lower() in SUFFIX:
        w[i] = DIR1[w[i].lower()]
        i -= 1
    if i >= 1 and w[i].lower() in SUFFIX:
        w[i] = SUFFIX[w[i].lower()]
    if len(w) >= 3 and w[0].lower() in DIR1:
        w[0] = DIR1[w[0].lower()]
    if w[0].lower() in DIRS:
        w[0] = DIRS[w[0].lower()]
    return ' '.join(w)


def short_ref(ref):
    """I 75;I 85 -> I-75"""
    r = ref.split(';')[0].strip()
    m = re.match(r'^([A-Za-z]+)\s*-?\s*(\d+\w*)$', r)
    return '%s-%s' % (m.group(1), m.group(2)) if m else r


STOP = {'the', 'of', 'and', 'at', 'a', 'de', 'la', 'el', 'du', 'des', 'le', 'los', 'las', 'del'}


def words(name):
    s = unicodedata.normalize('NFKD', name.lower())
    s = ''.join(c for c in s if not unicodedata.combining(c))
    s = s.replace("'", '')
    ws = [w for w in re.split(r'[^a-z0-9]+', s) if w]
    out = [w for w in ws if w not in STOP] or ws
    return list(dict.fromkeys(out))


# ---------------------------------------------------------------- projection
W32 = float(1 << 32)


def merc(lon, lat):
    lat = np.clip(lat, -85.05, 85.05)
    x = (np.asarray(lon) + 180.0) / 360.0 * W32
    y = (1.0 - np.arcsinh(np.tan(np.radians(lat))) / math.pi) / 2.0 * W32
    return x, y


def unmerc(x, y):
    lon = x / W32 * 360.0 - 180.0
    lat = math.degrees(math.atan(math.sinh(math.pi * (1 - 2 * y / W32))))
    return lon, lat


def project(geoms):
    def f(c):
        x, y = merc(c[:, 0], c[:, 1])
        return np.column_stack([x, y])
    return shapely.transform(geoms, f)


def meters_per_unit(lat):
    return 40075016.686 * math.cos(math.radians(lat)) / W32


# ---------------------------------------------------------------- Geofabrik
def fetch(url, path):
    tmp = path + '.part'
    print('  downloading %s' % url)
    with urllib.request.urlopen(urllib.request.Request(url, headers={'User-Agent': 'tinydeck-maps/1.0'})) as r, open(tmp, 'wb') as o:
        total = int(r.headers.get('Content-Length') or 0)
        got, last = 0, 0
        while True:
            b = r.read(1 << 20)
            if not b:
                break
            o.write(b)
            got += len(b)
            if total and time.time() - last > 2:
                last = time.time()
                print('    %d / %d MB' % (got >> 20, total >> 20), flush=True)
    os.replace(tmp, path)


def regions_for(box):
    """The smallest Geofabrik extracts that together cover the box (a state, a province...)."""
    os.makedirs(DATA, exist_ok=True)
    ip = os.path.join(DATA, 'geofabrik-index-v1.json')
    if not os.path.exists(ip):
        fetch(INDEX_URL, ip)
    feats = json.load(open(ip))['features']
    parents = {f['properties'].get('parent') for f in feats}
    byid = {f['properties']['id']: f['properties'] for f in feats}
    cands = []
    for f in feats:
        p = f['properties']
        if p['id'] in parents or 'pbf' not in p.get('urls', {}):
            continue   # only the leaves: they cover their parents between them
        g = shapely.geometry.shape(f['geometry'])
        if g.intersection(box).area > 0.01 * box.area:
            chain, q = [], p
            while q:
                chain.append(q['id'])
                q = byid.get(q.get('parent'))
            cands.append((g.area, g, p['id'], p['name'], p['urls']['pbf'], chain))
    # smallest first; a bigger one only if it covers ground the smaller ones don't (Geofabrik also has
    # groups like "US South" that overlap the states)
    cands.sort(key=lambda c: c[0])
    out, covered = [], None
    for area, g, rid, rname, url, chain in cands:
        part = g.intersection(box)
        new = part if covered is None else part.difference(covered)
        if new.area > 0.01 * box.area:
            out.append((part.area, rid, rname, url, chain))
            covered = part if covered is None else covered.union(part)
    return out


def region_by_id(rid):
    """A Geofabrik extract by its id (us/georgia): its outline and the regions_for() entry."""
    os.makedirs(DATA, exist_ok=True)
    ip = os.path.join(DATA, 'geofabrik-index-v1.json')
    if not os.path.exists(ip):
        fetch(INDEX_URL, ip)
    feats = json.load(open(ip))['features']
    byid = {f['properties']['id']: f['properties'] for f in feats}
    for f in feats:
        p = f['properties']
        if p['id'] == rid and 'pbf' in p.get('urls', {}):
            g = shapely.geometry.shape(f['geometry'])
            chain, q = [], p   # its parents too: 'us' among them means miles
            while q:
                chain.append(q['id'])
                q = byid.get(q.get('parent'))
            return g, (g.area, rid, p['name'], p['urls']['pbf'], chain)
    sys.exit('no Geofabrik extract called %r (ids look like us/georgia)' % rid)


# ---------------------------------------------------------------- reading OSM
def tag(t, k):
    v = t.get(k)
    return v if v else None


def line_class(t):
    hw = tag(t, 'highway')
    if hw:
        c = ROADS.get(hw)
        if c is None or t.get('area') == 'yes':
            return None
        if c == L_SERVICE and t.get('service') in ('driveway', 'parking_aisle', 'drive-through', 'emergency_access'):
            return None
        if c == L_PATH and t.get('footway') in ('sidewalk', 'crossing', 'traffic_island', 'access_aisle'):
            return None
        if t.get('access') in ('private', 'no') and c in (L_SERVICE, L_PATH):
            return None
        return c
    rw = tag(t, 'railway')
    if rw:
        if rw in ('rail', 'narrow_gauge'):
            return L_RAIL if t.get('service') not in ('yard', 'siding', 'crossover') else None
        if rw in ('subway', 'light_rail', 'tram', 'monorail'):
            return L_SUBWAY
        return None
    ww = tag(t, 'waterway')
    if ww in ('river', 'canal'):
        return L_RIVER
    if ww == 'stream':
        return L_STREAM
    if t.get('aeroway') == 'runway':
        return L_RUNWAY
    return None


def area_class(t):
    g = t.get
    if g('natural') == 'water' or g('water') or g('landuse') in ('reservoir', 'basin') or g('waterway') == 'riverbank':
        return A_WATER
    if g('natural') == 'wood' or g('landuse') == 'forest':
        return A_FOREST
    if g('leisure') in ('park', 'garden', 'nature_reserve', 'dog_park', 'playground', 'golf_course') or g('boundary') == 'national_park':
        return A_PARK
    if g('landuse') in ('grass', 'meadow', 'village_green', 'recreation_ground') or g('leisure') == 'common':
        return A_GRASS
    if g('leisure') in ('pitch', 'stadium', 'track'):
        return A_PITCH
    if g('landuse') == 'cemetery' or g('amenity') == 'grave_yard':
        return A_CEMETERY
    if g('amenity') in ('university', 'college', 'school') or g('landuse') == 'education':
        return A_CAMPUS
    if g('amenity') == 'hospital':
        return A_HOSPITAL
    if g('aeroway') == 'aerodrome':
        return A_AIRPORT
    if g('aeroway') in ('apron', 'runway', 'taxiway'):
        return A_APRON
    if g('landuse') in ('industrial', 'railway'):
        return A_INDUSTRIAL
    if g('landuse') in ('commercial', 'retail'):
        return A_COMMERCIAL
    if g('building') and g('building') != 'no':
        return A_BUILDING
    return None


POI_KEYS = ('amenity', 'tourism', 'shop', 'leisure', 'historic', 'railway', 'public_transport', 'aeroway', 'office', 'healthcare', 'craft')
POI_RANK = {   # tag value: (label rank 0-15, search importance, words for the detail)
    'attraction': (8, 185), 'museum': (8, 185), 'zoo': (7, 190), 'aquarium': (7, 190), 'theme_park': (7, 190),
    'stadium': (7, 190), 'university': (7, 200), 'college': (8, 180), 'hospital': (8, 185), 'library': (10, 140),
    'townhall': (9, 150), 'courthouse': (10, 140), 'theatre': (10, 150), 'cinema': (11, 130), 'arts_centre': (10, 140),
    'mall': (9, 170), 'department_store': (11, 130), 'supermarket': (12, 120), 'school': (12, 135),
    'place_of_worship': (13, 110), 'police': (12, 120), 'fire_station': (13, 110), 'post_office': (12, 120),
    'hotel': (11, 130), 'marketplace': (10, 140), 'monument': (10, 140), 'memorial': (12, 120), 'viewpoint': (11, 130),
    'restaurant': (13, 110), 'cafe': (13, 105), 'bar': (13, 105), 'pub': (13, 105), 'fast_food': (14, 95),
    'pharmacy': (13, 105), 'bank': (14, 95), 'fuel': (14, 95), 'parking': (15, 60), 'sports_centre': (11, 130),
}


POI_SKIP = {'parking', 'parking_entrance', 'parking_space', 'bicycle_parking', 'motorcycle_parking', 'bench', 'waste_basket',
            'vending_machine', 'atm', 'charging_station', 'toilets', 'telephone', 'post_box', 'drinking_water', 'recycling',
            'shelter', 'taxi', 'clock', 'grit_bin', 'waste_disposal', 'car_sharing', 'bicycle_rental', 'bicycle_repair_station',
            'information', 'picnic_table', 'fire_hydrant', 'hunting_stand', 'compressed_air', 'water_point', 'loading_dock'}


def poi_of(t):
    """(category label, rank, importance, search kind) for a named point of interest, or None."""
    name = t.get('name', '')
    if 'Entrance' in name or 'Parking' in name or 'Exit' in name:
        return None
    for k in POI_KEYS:
        v = t.get(k)
        if not v or v in ('yes', 'no'):
            continue
        if k in ('railway', 'public_transport'):
            if v in ('station', 'halt') and (k == 'railway' or t.get('railway') is None):
                return ('Station', 7, 180, K_STATION)
            continue
        if k == 'aeroway':
            if v == 'aerodrome':
                return ('Airport', 3, 215, K_AIRPORT)
            continue
        if v in POI_SKIP:
            return None
        r = POI_RANK.get(v)
        label = v.replace('_', ' ').capitalize()
        if r:
            return (label, r[0], r[1], K_POI)
        return (label, 15, 90, K_POI)
    return None


PLACES = {'city': (P_CITY, 0, 250, 12), 'town': (P_TOWN, 2, 230, 13), 'village': (P_TOWN, 4, 215, 14),
          'suburb': (P_SUBURB, 4, 210, 14), 'quarter': (P_NEIGHBOURHOOD, 6, 195, 15),
          'neighbourhood': (P_NEIGHBOURHOOD, 6, 195, 15), 'borough': (P_SUBURB, 3, 215, 13)}


class Reader:
    def __init__(self, box, buildings):
        self.box = box
        self.bx0, self.by0, self.bx1, self.by1 = box.bounds
        self.buildings = buildings
        self.lines = []      # cls, flags, name, label, lon/lat coords
        self.areas = []      # cls, name, wkb
        self.places = []     # cls, rank, importance, zoom, name, lon, lat
        self.pois = []       # label, rank, importance, kind, name, lon, lat
        self.seen = set()
        self.fab = osmium.geom.WKBFactory()

    def inside(self, lon, lat):
        return self.bx0 <= lon <= self.bx1 and self.by0 <= lat <= self.by1

    def read(self, pbf):
        keys = ['highway', 'railway', 'waterway', 'aeroway', 'natural', 'water', 'landuse', 'leisure', 'amenity',
                'place', 'tourism', 'shop', 'historic', 'public_transport', 'boundary', 'office', 'healthcare', 'craft']
        akeys = ['natural', 'water', 'landuse', 'leisure', 'amenity', 'aeroway', 'waterway', 'boundary', 'tourism', 'shop', 'historic']
        if self.buildings:
            keys.append('building')
            akeys.append('building')
        fp = (osmium.FileProcessor(pbf).with_locations().with_areas(OF.KeyFilter(*akeys)).with_filter(OF.KeyFilter(*keys)))
        n = 0
        t0 = time.time()
        for o in fp:
            n += 1
            if n % 500000 == 0:
                print('    %dk objects, %d lines, %d areas, %.0fs' % (n // 1000, len(self.lines), len(self.areas), time.time() - t0), flush=True)
            if o.is_node():
                self.node(o)
            elif o.is_way():
                self.way(o)
            elif o.is_area():
                self.area(o)

    def node(self, o):
        loc = o.location
        if not loc.valid() or not self.inside(loc.lon, loc.lat):
            return
        t = o.tags
        name = latin1(t.get('name', ''))
        if not name:
            return
        key = ('n', o.id)
        if key in self.seen:
            return
        self.seen.add(key)
        pl = t.get('place')
        if pl in PLACES:
            c, r, imp, z = PLACES[pl]
            pop = t.get('population', '')
            if c == P_CITY and pop.isdigit() and int(pop) < 100000:
                r = 1
            self.places.append((c, r, imp, z, name, loc.lon, loc.lat))
            return
        p = poi_of(t)
        if p:
            self.pois.append(p + (name, loc.lon, loc.lat))

    def way(self, o):
        t = o.tags
        c = line_class(t)
        if c is None:
            return
        nodes = o.nodes
        ok = False
        for nd in nodes:
            if nd.location.valid() and self.inside(nd.lon, nd.lat):
                ok = True
                break
        if not ok:
            # a long way can cross the box with no node inside: check its extent
            xs = [nd.lon for nd in nodes if nd.location.valid()]
            ys = [nd.lat for nd in nodes if nd.location.valid()]
            if not xs or max(xs) < self.bx0 or min(xs) > self.bx1 or max(ys) < self.by0 or min(ys) > self.by1 or len(xs) < 2:
                return
            if not shapely.intersects(shapely.LineString(list(zip(xs, ys))), self.box):
                return
        key = ('w', o.id)
        if key in self.seen:
            return
        self.seen.add(key)
        coords = [(nd.lon, nd.lat) for nd in nodes if nd.location.valid()]
        if len(coords) < 2:
            return
        fl = 0
        b = t.get('bridge')
        if b and b != 'no':
            fl |= FL_BRIDGE
        tu = t.get('tunnel')
        if tu and tu != 'no' and tu != 'building_passage':
            fl |= FL_TUNNEL
        name = latin1(t.get('name', ''))
        if name and c not in (L_RAIL, L_SUBWAY, L_RIVER, L_STREAM, L_RUNWAY):
            name = short_street(name)
        label = name
        ref = t.get('ref')
        if c in (L_MOTORWAY, L_TRUNK) and ref:
            label = short_ref(latin1(ref))
        elif c == L_LINK:
            label = ''
        self.lines.append((c, fl, name, label, coords))

    def area(self, o):
        t = o.tags
        c = area_class(t)
        name = latin1(t.get('name', ''))
        poi = poi_of(t) if name else None
        if c is None and not poi:
            return
        if c == A_BUILDING and not self.buildings:
            c = None
            if not poi:
                return
        key = ('a', o.from_way(), o.orig_id())
        if key in self.seen:
            return
        try:
            wkb = self.fab.create_multipolygon(o)
        except Exception:
            return
        g = shapely.from_wkb(bytes.fromhex(wkb))
        if not g.intersects(self.box):
            return
        self.seen.add(key)
        self.areas.append((c, name, g, poi, t.get('leisure') == 'golf_course'))


def polygons(g):
    """The polygons in g, however deep (make_valid and clipping can nest them in collections)."""
    out = []
    for p in shapely.get_parts(g):
        if p.geom_type == 'Polygon':
            out.append(p)
        elif p.geom_type in ('MultiPolygon', 'GeometryCollection'):
            out += polygons(p)
    return out


# ---------------------------------------------------------------- trails and camps
# Hiking routes (OSM route relations), named paths that are trails (a park's loop, a greenway) and
# campgrounds. They go into the tiles (a dashed line; a marker that carries the trail's number) and
# into trails.dat: what the Cardputer lists, describes and follows a hike along (shared/maptrails.h).
TRAIL_ROUTES = ('hiking', 'foot', 'walking', 'running')
TRAIL_WORD = re.compile(r'\b(trails?|paths?|loop|greenway|walk|trace|spur|connector|beltline|boardwalk|towpath|footpath|'
                        r'nature|hike|hiking|overlook|rail[- ]trail|multi[- ]use|summit|ridge|falls)\b', re.I)
ROAD_WORD = re.compile(r'\b(street|st|avenue|ave|road|rd|drive|dr|boulevard|blvd|lane|ln|parkway|pkwy|highway|hwy|'
                       r'court|ct|place|pl|circle|cir|sidewalk)\.?$', re.I)
SAC = {'hiking': 0, 'mountain_hiking': 1, 'demanding_mountain_hiking': 2, 'alpine_hiking': 3,
       'demanding_alpine_hiking': 3, 'difficult_alpine_hiking': 3}
PAVED = {'paved', 'asphalt', 'concrete', 'paving_stones', 'concrete:plates', 'concrete:lanes', 'sett', 'metal', 'wood'}
UNPAVED = {'unpaved', 'gravel', 'fine_gravel', 'dirt', 'earth', 'ground', 'grass', 'sand', 'mud', 'compacted', 'rock',
           'pebblestone', 'woodchips'}
TRAIL_TAGS = ('name', 'description', 'sac_scale', 'surface', 'operator', 'roundtrip', 'dog', 'access', 'foot',
              'trail_visibility', 'highway', 'wheelchair', 'route')
CAMP_TAGS = ('name', 'description', 'operator', 'fee', 'tents', 'caravans', 'toilets', 'drinking_water', 'shower',
             'power_supply', 'reservation', 'website', 'phone', 'backcountry', 'access', 'tourism', 'openfire',
             'campfire', 'dog')
TK_TRAIL, TK_ROUTE, TK_CAMP = 0, 1, 2
TF_LOOP, TF_PAVED, TF_UNPAVED = 1, 2, 4
# what a camp has (bits)
CF_TENTS, CF_RV, CF_TOILETS, CF_WATER, CF_SHOWERS, CF_FEE, CF_FREE, CF_POWER, CF_FIRE, CF_DOGS, CF_RESERVE = (1 << i for i in range(11))
MAX_TRAIL_PTS = 1000   # a trail's line, as a hike follows it (the CYD holds it too)
DIFFICULTY = ('Easy', 'Moderate', 'Hard', 'Expert')


def keep_tags(t, keys):
    return {k: t.get(k) for k in keys if t.get(k)}


def trailish(t):
    """A named way that is a trail (not a sidewalk, a driveway or a forest road)."""
    hw = t.get('highway')
    if hw not in ('path', 'footway', 'track', 'bridleway', 'cycleway', 'steps', 'pedestrian'):
        return False
    if t.get('footway') in ('sidewalk', 'crossing', 'traffic_island', 'access_aisle') or t.get('foot') == 'no':
        return False
    if t.get('access') in ('private', 'no') and t.get('foot') not in ('yes', 'designated', 'permissive'):
        return False
    nm = t.get('name', '')
    if ROAD_WORD.search(nm) and not TRAIL_WORD.search(nm):
        return False
    if hw in ('path', 'bridleway'):
        return True
    return bool(TRAIL_WORD.search(nm)) or 'sac_scale' in t or 'trail_visibility' in t


def read_trails(pbf, box, out):
    """The walking routes, the named paths that are trails, camps, trailheads and car parks in the box."""
    bx0, by0, bx1, by1 = box.bounds
    routes = []
    for o in osmium.FileProcessor(pbf, osmium.osm.RELATION).with_filter(OF.KeyFilter('route')):
        t = o.tags
        r, nm = t.get('route'), t.get('name', '')
        if not nm or not (r in TRAIL_ROUTES or (r in ('bicycle', 'mtb', 'horse') and TRAIL_WORD.search(nm))):
            continue
        ws = [m.ref for m in o.members if m.type == 'w']
        if ws:
            routes.append((keep_tags(t, TRAIL_TAGS), ws))
    want = {w for _, ws in routes for w in ws}
    ways = {}

    def inside(lon, lat):
        return bx0 <= lon <= bx1 and by0 <= lat <= by1

    fp = osmium.FileProcessor(pbf, osmium.osm.NODE | osmium.osm.WAY).with_locations().with_filter(OF.KeyFilter('highway', 'tourism', 'amenity'))
    for o in fp:
        t = o.tags
        if o.is_node():
            loc = o.location
            if not loc.valid() or not inside(loc.lon, loc.lat):
                continue
            if t.get('highway') == 'trailhead':
                out['heads'].append((loc.lon, loc.lat))
            elif t.get('amenity') == 'parking':
                out['parking'].append((loc.lon, loc.lat))
            elif t.get('tourism') in ('camp_site', 'caravan_site') and t.get('name'):
                out['camps'].append((keep_tags(t, CAMP_TAGS), loc.lon, loc.lat))
            continue
        named = bool(t.get('name'))
        camp = named and t.get('tourism') in ('camp_site', 'caravan_site')
        park = t.get('amenity') == 'parking'
        trail = named and trailish(t)
        if not (o.id in want or trail or camp or park):
            continue
        c = [(n.lon, n.lat) for n in o.nodes if n.location.valid()]
        if len(c) < 2 or not any(inside(x, y) for x, y in c[::max(1, len(c) // 16)] + [c[-1]]):
            continue
        if o.id in want:
            ways[o.id] = (c, keep_tags(t, ('surface', 'sac_scale')))
        if trail:
            out['paths'].append((keep_tags(t, TRAIL_TAGS), c))
        if camp or park:
            xs, ys = zip(*c)
            if camp:
                out['camps'].append((keep_tags(t, CAMP_TAGS), sum(xs) / len(xs), sum(ys) / len(ys)))
            else:
                out['parking'].append((sum(xs) / len(xs), sum(ys) / len(ys)))
    for tags, ws in routes:
        parts = [ways[w] for w in ws if w in ways]
        if parts:
            out['routes'].append((tags, [p[0] for p in parts], [p[1] for p in parts]))


def seg_len(a):
    return float(np.hypot(*np.diff(a, axis=0).T).sum()) if len(a) > 1 else 0.0


def chain(parts, gap):
    """One path through line pieces: the longest, then the piece whose end is nearest either end of the
    path so far (within gap), again and again."""
    rest = sorted((np.asarray(p, float) for p in parts if len(p) >= 2), key=lambda a: -seg_len(a))
    if not rest:
        return None
    path = rest.pop(0)
    while rest:
        best = None
        for i, a in enumerate(rest):
            for at_end in (True, False):
                pe = path[-1] if at_end else path[0]
                for q in (a, a[::-1]):
                    d = math.hypot(*(q[0] - pe)) if at_end else math.hypot(*(q[-1] - pe))
                    if d <= gap and (best is None or d < best[0]):
                        best = (d, i, at_end, q)
        if best is None:
            break
        d, i, at_end, q = best
        if at_end:
            path = np.vstack([path, q[1:] if d < 1e-6 else q])
        else:
            path = np.vstack([q[:-1] if d < 1e-6 else q, path])
        rest.pop(i)
    return path


def proj_list(c):
    x, y = merc(np.array([p[0] for p in c], float), np.array([p[1] for p in c], float))
    return np.column_stack([x, y])


def fmt_len(m, imperial):
    if imperial:
        mi = m / 1609.344
        return '%.1f mi' % mi if mi < 10 else '%.0f mi' % mi
    return '%.1f km' % (m / 1000) if m < 10000 else '%.0f km' % (m / 1000)


def fmt_time(minutes):
    h, m = divmod(int(round(minutes / 5.0)) * 5 if minutes > 30 else int(round(minutes)), 60)
    return '%d h %d min' % (h, m) if h and m else '%d h' % h if h else '%d min' % max(1, m)


def make_trails(td, L, lgeom, areas, ageom, near, imperial, wbox):
    """The trails and camps in trails.dat, in its order: dicts (kind, name, detail, desc, path in world
    units from where you start, length in metres...)."""
    out = []
    # where people start: trailheads and car parks, else the road nearest an end
    hp = td['heads'] + td['parking']
    hx, hy = merc(np.array([p[0] for p in hp], float), np.array([p[1] for p in hp], float))
    htree = shapely.STRtree(shapely.points(np.column_stack([hx, hy]))) if hp else None
    roads = [i for i, l in enumerate(L) if l[0] in (L_MINOR, L_SERVICE, L_TERTIARY, L_SECONDARY, L_PRIMARY)]
    rtree = shapely.STRtree(lgeom[roads]) if roads else None
    parks = [(nm, ageom[i]) for i, (c, nm, _, _, _) in enumerate(areas)
             if nm and c in (A_PARK, A_FOREST) and ageom[i] is not None and not ageom[i].is_empty]
    ptree = shapely.STRtree([g for _, g in parks]) if parks else None

    def mpu_at(y):
        return meters_per_unit(unmerc(0, y)[1])

    def nearest_m(tree, g, m, within):
        if tree is None:
            return math.inf
        idx, dist = tree.query_nearest(g, max_distance=within / m, return_distance=True)
        return float(dist.min()) * m if len(idx) else math.inf

    def park_of(p, m):
        if ptree is None:
            return ''
        g = shapely.Point(p)
        idx = ptree.query(g, predicate='intersects')
        if len(idx):   # the smallest that has it (a park inside a national forest: the park)
            return min((parks[i] for i in idx), key=lambda q: q[1].area)[0]
        idx = ptree.query_nearest(g, max_distance=250 / m)
        return parks[idx[0]][0] if len(idx) else ''

    def add(kind, tags, path, surfaces, sacs):
        if path is None or len(path) < 2:
            return
        m = mpu_at(path[0][1])
        length = seg_len(path) * m
        if length < (200 if kind == TK_ROUTE else 300):
            return
        loop = math.hypot(*(path[-1] - path[0])) * m < 80
        if loop:   # start where people do: the point nearest a trailhead or car park
            line = shapely.LineString(path)
            idx = htree.query_nearest(line, max_distance=400 / m) if htree is not None else []
            if len(idx):
                h = np.array([hx[idx[0]], hy[idx[0]]])
                k = int(np.argmin(((path - h) ** 2).sum(1)))
                ring = path[:-1] if math.hypot(*(path[-1] - path[0])) < 1e-6 else path
                path = np.vstack([ring[k:], ring[:k + 1]])
        else:      # the end nearer a trailhead or car park, else nearer a road
            a, b = shapely.Point(path[0]), shapely.Point(path[-1])
            sa, sb = nearest_m(htree, a, m, 600), nearest_m(htree, b, m, 600)
            if sa == sb == math.inf:
                sa, sb = nearest_m(rtree, a, m, 800), nearest_m(rtree, b, m, 800)
            if sb < sa:
                path = path[::-1]
        if not wbox.contains(shapely.Point(path[0])):
            return
        tol, line = 2.0 / m, shapely.LineString(path)
        s = shapely.simplify(line, tol)
        while len(s.coords) > MAX_TRAIL_PTS:
            tol *= 1.6
            s = shapely.simplify(line, tol)
        path = np.asarray(s.coords)
        length = seg_len(path) * m   # the line as kept (what the deck measures)
        su = [s for s in surfaces if s]
        paved = sum(s in PAVED for s in su)
        unpaved = sum(s in UNPAVED for s in su)
        sac = [SAC[s] for s in sacs if s in SAC]
        rated = bool(sac)
        diff = max(sac) if sac else 0 if paved > unpaved or length < 3000 else 1 if length < 10000 else 2
        speed = (4.5 if paved > unpaved else 4.0, 3.5, 3.0, 2.4)[diff]     # km/h
        est = length / 1000 / speed * 60
        nm = latin1(tags.get('name', ''))
        park = park_of(path[0], m)
        detail = park if park and park.lower() != nm.lower() else near(path[0][0], path[0][1])
        # what it is, in a few words: its own description first, then what the map knows
        said = []
        if tags.get('description'):
            said.append(latin1(tags['description']).rstrip('.') + '.')
        ground = ' paved' if paved > unpaved else ''
        said.append('A %s%s %s%s%s.' % (fmt_len(length, imperial), ground, 'loop' if loop else 'trail',
                                        ('' if not park or park.lower() in nm.lower() else ' in %s' % park if length < 4000 else
                                         ', starting at %s' % park),
                                        ', on dirt and gravel' if unpaved > paved else ''))
        if not loop:
            said.append('%s there and back.' % fmt_len(2 * length, imperial))
        if rated:
            said.append(('Easy going.', 'Some climbs and rough ground.', 'Steep and rough in places: good shoes.',
                         'Scrambling: sure footing needed.')[diff])
        dog = tags.get('dog')
        if dog in ('leashed', 'yes', 'no'):
            said.append({'leashed': 'Dogs on a leash.', 'yes': 'Dogs welcome.', 'no': 'No dogs.'}[dog])
        if tags.get('wheelchair') == 'yes':
            said.append('Wheelchair friendly.')
        if tags.get('operator'):
            said.append('Run by %s.' % latin1(tags['operator']))
        r = 2 if length >= 15000 else 4 if length >= 5000 else 6 if length >= 2000 else 8
        out.append(dict(kind=kind, name=nm, detail=detail, desc=' '.join(said)[:600], path=path, length=length,
                        est_min=int(round(est)), diff=diff, flags=(TF_LOOP if loop else 0) | (TF_PAVED if paved > unpaved else 0) |
                        (TF_UNPAVED if unpaved > paved else 0), surface=1 if paved > unpaved else 2 if unpaved else 0,
                        dog={'leashed': 1, 'yes': 1, 'no': 2}.get(dog, 0), facil=0, rank=r,
                        what='Loop trail' if loop else 'Trail'))

    # routes first: they are what people mean by "the trail"
    route_lines = []
    for tags, parts, ptags in td['routes']:
        if tags.get('route') != 'hiking' and not TRAIL_WORD.search(tags.get('name', '')):
            continue   # a town's walking tour, a school's walking route
        pieces = [np.asarray(p.coords) for p in shapely.get_parts(shapely.line_merge(shapely.multilinestrings(
            [shapely.LineString(proj_list(c)) for c in parts])))]
        if not pieces:
            continue
        m = mpu_at(pieces[0][0][1])
        path = chain(pieces, 150 / m)
        n0 = len(out)
        add(TK_ROUTE, tags, path, [t.get('surface') for t in ptags] + [tags.get('surface')],
            [t.get('sac_scale') for t in ptags] + [tags.get('sac_scale')])
        if len(out) > n0:
            route_lines.append(shapely.LineString(out[-1]['path']))
    rtrees = shapely.STRtree(route_lines) if route_lines else None
    # named paths: each connected stretch of a name is a trail (the "Blue Trail" of one park, then another's)
    by_name = {}
    for tags, c in td['paths']:
        by_name.setdefault(tags['name'], []).append((tags, c))
    for nm, items in by_name.items():
        merged = shapely.line_merge(shapely.multilinestrings([shapely.LineString(proj_list(c)) for _, c in items]))
        pieces = [np.asarray(p.coords) for p in shapely.get_parts(merged) if p.length > 0]
        if not pieces:
            continue
        m = mpu_at(pieces[0][0][1])
        parent = list(range(len(pieces)))

        def find(i):
            while parent[i] != i:
                parent[i] = parent[parent[i]]
                i = parent[i]
            return i
        if len(pieces) > 1:
            tree = shapely.STRtree([shapely.LineString(p) for p in pieces])
            for i, p in enumerate(pieces):
                for e in (p[0], p[-1]):
                    for j in tree.query(shapely.Point(e).buffer(25 / m)):
                        parent[find(i)] = find(int(j))
        groups = {}
        for i in range(len(pieces)):
            groups.setdefault(find(i), []).append(pieces[i])
        tags = dict(items[0][0])
        for g in groups.values():
            path = chain(g, 25 / m)
            if path is None:
                continue
            if rtrees is not None:   # mostly along a route (the route's own ways, by another name): the route has it
                _, dist = rtrees.query_nearest(shapely.points(path), return_distance=True, all_matches=False)
                if np.mean(dist * m < 25) > 0.6:
                    continue
            add(TK_TRAIL, tags, path, [t.get('surface') for t, _ in items], [t.get('sac_scale') for t, _ in items])
    # the same trail twice (a route both ways, a route and its copy): once
    keep, seen = [], {}
    for tr in sorted(out, key=lambda t: -t['length']):
        k = tr['name'].lower()
        p0, p1 = tr['path'][0], tr['path'][-1]
        m = mpu_at(p0[1])
        if any(min(math.hypot(*(p0 - q0)), math.hypot(*(p0 - q1))) * m < 300 and min(math.hypot(*(p1 - q0)), math.hypot(*(p1 - q1))) * m < 300
               for q0, q1 in seen.get(k, ())):
            continue
        seen.setdefault(k, []).append((p0, p1))
        keep.append(tr)
    out = keep
    # camps
    done = []
    for tags, lon, lat in td['camps']:
        x, y = merc(lon, lat)
        p = np.array([[float(x), float(y)]])
        if not wbox.contains(shapely.Point(p[0])):
            continue
        m = mpu_at(p[0][1])
        nm = latin1(tags.get('name', ''))
        if any(nm == d[0] and math.hypot(*(p[0] - d[1])) * m < 400 for d in done):
            continue   # the same camp as a point and as an area
        done.append((nm, p[0]))
        g = tags.get
        rv = g('tourism') == 'caravan_site' or g('caravans') == 'yes'
        back = g('backcountry') == 'yes'
        f = 0
        f |= CF_TENTS if g('tents') != 'no' and g('tourism') == 'camp_site' else 0
        f |= CF_RV if rv else 0
        f |= CF_TOILETS if g('toilets') in ('yes', 'flush', 'pitlatrine') else 0
        f |= CF_WATER if g('drinking_water') == 'yes' else 0
        f |= CF_SHOWERS if g('shower') in ('yes', 'hot') else 0
        f |= CF_FEE if g('fee') == 'yes' else CF_FREE if g('fee') == 'no' else 0
        f |= CF_POWER if g('power_supply') == 'yes' else 0
        f |= CF_FIRE if 'yes' in (g('openfire'), g('campfire')) else 0
        f |= CF_DOGS if g('dog') in ('yes', 'leashed') else 0
        f |= CF_RESERVE if g('reservation') in ('required', 'recommended', 'yes') else 0
        what = 'Backcountry campsite' if back else 'RV park' if g('tourism') == 'caravan_site' else 'Campground'
        has = [w for b, w in ((CF_TENTS, 'tent sites'), (CF_RV, 'RV sites'), (CF_POWER, 'power'), (CF_TOILETS, 'toilets'),
                              (CF_SHOWERS, 'showers'), (CF_WATER, 'drinking water'), (CF_FIRE, 'fire rings')) if f & b]
        said = []
        if g('description'):
            said.append(latin1(g('description')).rstrip('.') + '.')
        park = park_of(p[0], m)
        said.append('%s%s%s.' % (what, ' in ' + park if park and park.lower() not in nm.lower() else '',
                                 ' with ' + (', '.join(has[:-1]) + ' and ' + has[-1] if len(has) > 1 else has[0]) if has else ''))
        if f & CF_FEE:
            said.append('Fee to stay.')
        elif f & CF_FREE:
            said.append('Free to stay.')
        if f & CF_RESERVE:
            said.append('Reservations %s.' % ('required' if g('reservation') == 'required' else 'recommended'))
        if f & CF_DOGS:
            said.append('Dogs allowed.')
        if g('operator'):
            said.append('Run by %s.' % latin1(g('operator')))
        if g('phone'):
            said.append('Phone %s.' % latin1(g('phone')))
        if g('website'):
            said.append(latin1(g('website')))
        detail = park if park and park.lower() != nm.lower() else near(p[0][0], p[0][1])
        out.append(dict(kind=TK_CAMP, name=nm, detail=detail, desc=' '.join(said)[:600], path=p, length=0, est_min=0,
                        diff=255, flags=0, surface=0, dog=0, facil=f, rank=5, what=what))
    return out


def write_trails(path, trails):
    """trails.dat (shared/maptrails.h): a header, an index entry a trail, then their records."""
    idx, recs = bytearray(), bytearray()
    base = 32 + 32 * len(trails)
    for tr in trails:
        p = tr['path']
        q = np.rint(p).astype(np.int64) >> 5   # 32 world units: a quarter metre or so
        rec = bytearray()
        for s in (tr['name'], tr['detail']):
            e = s.encode('latin-1', 'replace')[:255]
            rec.append(len(e))
            rec += e
        d = tr['desc'].encode('latin-1', 'replace')[:900]
        rec += struct.pack('<H', len(d)) + d
        rec += struct.pack('<BBH', tr['surface'], tr['dog'], tr['facil'])
        rec += struct.pack('<HII', len(q), int(q[0][0]), int(q[0][1]))
        px, py = int(q[0][0]), int(q[0][1])
        for x, y in q[1:].tolist():
            uv(rec, zz(x - px))
            uv(rec, zz(y - py))
            px, py = x, y
        (sx, sy), (ex, ey) = p[0], p[-1]
        idx += struct.pack('<6IHBBB3x', int(sx), int(sy), int(ex), int(ey), base + len(recs), int(tr['length']),
                           min(65535, tr['est_min']), tr['kind'], tr['flags'], tr['diff'])
        recs += rec
    with open(path, 'wb') as f:
        f.write(struct.pack('<4sHHII', b'TDTR', 1, 0, len(trails), 32) + bytes(16) + idx + recs)


# ---------------------------------------------------------------- encoding
def uv(b, v):
    while True:
        x = v & 0x7F
        v >>= 7
        if v:
            b.append(x | 0x80)
        else:
            b.append(x)
            return


def zz(v):
    return (v << 1) ^ (v >> 63) if v < 0 else v << 1


def enc_pts(b, pts):
    px = py = 0
    for x, y in pts:
        uv(b, zz(x - px))
        uv(b, zz(y - py))
        px, py = x, y


def quant(coords, ox, oy, unit, closed=False):
    """World coordinates -> tile units, with repeats removed."""
    q = np.rint((coords - (ox, oy)) / unit).astype(np.int64)
    if len(q) == 0:
        return []
    keep = np.ones(len(q), bool)
    keep[1:] = np.any(q[1:] != q[:-1], axis=1)
    q = q[keep]
    out = [tuple(p) for p in q.tolist()]
    if closed and len(out) > 1 and out[0] == out[-1]:
        out.pop()
    return out


class TileBuilder:
    def __init__(self):
        self.feats = []      # (order, drop priority, bytes, name)

    def add(self, order, drop, cls, fl, name, body):
        self.feats.append((order, drop, cls, fl, name, bytes(body)))

    def encode(self, limit):
        feats = sorted(self.feats, key=lambda f: f[0])
        dropped = 0
        while True:
            names = {}
            for f in feats:
                if f[4] and f[4] not in names and len(names) < MAX_STR:
                    names[f[4]] = len(names)
            out = bytearray([1, 0])
            out += struct.pack('<HHH', len(names), len(feats), 0)
            for s in names:
                e = s.encode('latin-1')[:255]
                out.append(len(e))
                out += e
            for order, drop, cls, fl, name, body in feats:
                f2 = fl & ~FL_NAMED
                if name in names:
                    f2 |= FL_NAMED
                out.append(cls)
                out.append(f2)
                if name in names:
                    uv(out, names[name])
                uv(out, len(body))
                out += body
            if len(out) <= limit:
                return bytes(out), dropped
            # too big: let go of the least needed first
            worst = max(f[1] for f in feats)
            if worst <= 0:
                return bytes(out), dropped
            n0 = len(feats)
            # drop the biggest of the worst group in halves, so as little as possible goes
            group = sorted([f for f in feats if f[1] == worst], key=lambda f: len(f[5]))
            cut = group[len(group) // 2:] if len(group) > 1 else group
            cut_ids = set(map(id, cut))
            feats = [f for f in feats if id(f) not in cut_ids]
            dropped += n0 - len(feats)


DRAW_ORDER = {}   # class -> order within the tile (areas first, lines, points)


def drop_priority(cls, rank=0):
    """Which features give way first when a tile is too big (0: never)."""
    if cls == A_BUILDING:
        return 9
    if cls == L_PATH:
        return 8
    if cls == L_SERVICE:
        return 7
    if cls == P_POI and rank >= 12:
        return 6
    if cls in (L_STREAM, A_GRASS, A_PITCH, A_COMMERCIAL):
        return 5
    if cls in (P_POI, L_TRAIL):
        return 4
    if cls in (A_INDUSTRIAL, A_CEMETERY, A_FOREST):
        return 3
    if cls in (L_LINK, L_RUNWAY, A_APRON):
        return 2
    if cls in (L_RAIL, L_TERTIARY, A_CAMPUS, A_HOSPITAL, P_TRAIL, P_CAMP):
        return 1
    return 0


LV = None   # the level being made (build() sets it; tile_rows reads it, in this process or a forked one)


def tile_rows(rows):
    """The tiles of some rows of the level in LV: {(tx, ty): bytes}, features dropped to fit."""
    span, unit = LV['span'], LV['unit']
    ltree, lparts, lmeta = LV['ltree'], LV['lparts'], LV['lmeta']
    atree, aparts, ameta = LV['atree'], LV['aparts'], LV['ameta']
    m = MARGIN * unit
    out, dropped = {}, 0
    for ty in rows:
        for tx in range(LV['tx0'], LV['tx1'] + 1):
            b = TileBuilder()
            ox, oy = tx * span, ty * span
            rect = (ox - m, oy - m, ox + span + m, oy + span + m)
            rbox = shapely.box(*rect)
            if atree is not None:
                idx = atree.query(rbox)
                if len(idx):
                    clipped = shapely.clip_by_rect(np.array([aparts[i] for i in idx], dtype=object), *rect)
                    for i, g in zip(idx, clipped):
                        if g is None or g.is_empty:
                            continue
                        c = ameta[i]
                        body = bytearray()
                        rings = []
                        for poly in polygons(g):
                            for ring in [poly.exterior] + list(poly.interiors):
                                q = quant(np.asarray(ring.coords), ox, oy, unit, closed=True)
                                if len(q) >= 3:
                                    rings.append(q)
                        if not rings:
                            continue
                        uv(body, len(rings))
                        for q in rings:
                            uv(body, len(q))
                            enc_pts(body, q)
                        b.add((c, 0), drop_priority(c), c, 0, '', body)
            if ltree is not None:
                idx = ltree.query(rbox)
                if len(idx):
                    clipped = shapely.clip_by_rect(np.array([lparts[i] for i in idx], dtype=object), *rect)
                    for i, g in zip(idx, clipped):
                        if g is None or g.is_empty:
                            continue
                        c, fl, lab = lmeta[i]
                        for part in shapely.get_parts(g):
                            if part.geom_type != 'LineString':
                                continue
                            q = quant(np.asarray(part.coords), ox, oy, unit)
                            if len(q) < 2:
                                continue
                            body = bytearray()
                            uv(body, len(q))
                            enc_pts(body, q)
                            # bridges after everything else of theirs, tunnels first
                            order = (100 + c + (40 if fl & FL_BRIDGE else 0) - (40 if fl & FL_TUNNEL else 0), 0)
                            b.add(order, drop_priority(c), c, fl, lab, body)
            for f in LV['labels'].get((tx, ty), ()):
                b.add(*f)
            if b.feats:
                data, d = b.encode(MAX_TILE)
                dropped += d
                out[(tx, ty)] = data
    return out, dropped



# ---------------------------------------------------------------- the pack
def build(name, lat, lon, radius, buildings, out_root, region=None, open_zoom=13, jobs=1):
    t_start = time.time()
    if region:   # a whole extract: its own data only, out to its outline's box
        outline, reg = region_by_id(region)
        regs = [reg]
        bx0, by0, bx1, by1 = outline.bounds
        box = shapely.box(bx0, by0, bx1, by1)
        levels = REGION_LEVELS
        print('%s: all of %s, from %s' % (name, region, reg[2]))
    else:
        dlat = radius / 111.32
        dlon = radius / (111.32 * math.cos(math.radians(lat)))
        bx0, by0, bx1, by1 = lon - dlon, lat - dlat, lon + dlon, lat + dlat
        box = shapely.box(bx0, by0, bx1, by1)
        regs = regions_for(box)
        levels = LEVELS
        if not regs:
            sys.exit('no Geofabrik extract covers %.4f, %.4f' % (lat, lon))
        print('%s: %.1f km around %.4f, %.4f, from %s' % (name, radius, lat, lon, ', '.join(r[2] for r in regs)))
    rd = Reader(box, buildings)
    paths = []
    for _, rid, rname, url, _ in regs:
        path = os.path.join(DATA, os.path.basename(url))
        if not os.path.exists(path):
            fetch(url, path)
        paths.append(path)
    # what was read is kept, so building the same city again (another look, another size) is quick
    stamp = '|'.join('%s:%d' % (os.path.basename(p), os.path.getmtime(p)) for p in paths)
    where = re.sub(r'\W+', '_', region) if region else '%.4f-%.4f-%g' % (lat, lon, radius)
    cache = os.path.join(DATA, 'cache', '%s-%s%s.pickle' % (re.sub(r'\W+', '_', name.lower()), where, '-b' if buildings else ''))
    got = None
    if os.path.exists(cache):
        with open(cache, 'rb') as f:
            got = pickle.load(f)
        if got.get('stamp') != stamp:
            got = None
    if got:
        print('  using what was read before (%s)' % os.path.basename(cache))
        rd.lines, rd.areas, rd.places, rd.pois = got['lines'], got['areas'], got['places'], got['pois']
    else:
        for path in paths:
            print('  reading %s' % os.path.basename(path), flush=True)
            rd.read(path)
        os.makedirs(os.path.dirname(cache), exist_ok=True)
        with open(cache, 'wb') as f:
            pickle.dump({'stamp': stamp, 'lines': rd.lines, 'areas': rd.areas, 'places': rd.places, 'pois': rd.pois}, f, protocol=4)
    print('  %d lines, %d areas, %d places, %d points of interest (%.0fs)' % (len(rd.lines), len(rd.areas), len(rd.places), len(rd.pois), time.time() - t_start))
    mpu = meters_per_unit(lat)

    def keep_poi(label, nm):
        return label.lower().replace(' ', '_') not in POI_SKIP and not any(w in nm for w in ('Entrance', 'Parking', 'Exit'))
    rd.pois = [p for p in rd.pois if keep_poi(p[0], p[4])]
    rd.areas = [(c, nm, g, poi if poi and keep_poi(poi[0], nm) else None, golf) for (c, nm, g, poi, golf) in rd.areas]

    # world coordinates
    wx0, wy1 = merc(bx0, by0)
    wx1, wy0 = merc(bx1, by1)
    wx0, wy0, wx1, wy1 = float(wx0), float(wy0), float(wx1), float(wy1)
    wbox = shapely.box(wx0, wy0, wx1, wy1)
    L = rd.lines
    lgeom = project(np.array([shapely.LineString(c) for (_, _, _, _, c) in L], dtype=object))
    lcls = np.array([l[0] for l in L], np.int16)
    agoem_raw = project(np.array([a[2] for a in rd.areas], dtype=object)) if rd.areas else np.array([], dtype=object)
    agoem_raw = shapely.make_valid(agoem_raw) if len(agoem_raw) else agoem_raw

    # labels for named areas, and the points of interest that are areas
    places, pois = [], []
    for (c, r, imp, z, nm, plon, plat) in rd.places:
        x, y = merc(plon, plat)
        places.append((c, r, imp, z, nm, float(x), float(y)))
    for (lab, r, imp, kind, nm, plon, plat) in rd.pois:
        x, y = merc(plon, plat)
        pois.append((lab, r, imp, kind, nm, float(x), float(y), 0.0))
    area_labels = []   # cls, rank, name, x, y, area m2, extent
    for i, (c, nm, _, poi, golf) in enumerate(rd.areas):
        g = agoem_raw[i]
        if g is None or g.is_empty:
            continue
        a_m2 = g.area * mpu * mpu
        if nm and c in (A_PARK, A_WATER, A_FOREST, A_CAMPUS, A_HOSPITAL, A_AIRPORT, A_CEMETERY, A_PITCH):
            p = g.point_on_surface()
            b = g.bounds
            area_labels.append((c, nm, p.x, p.y, a_m2, max(b[2] - b[0], b[3] - b[1]), golf))
        if poi and c not in (A_AIRPORT,):
            p = g.point_on_surface()
            b = g.bounds
            pois.append(poi + (nm, p.x, p.y, max(b[2] - b[0], b[3] - b[1])))

    # where a thing is: its neighbourhood, else the nearest town
    hoods = [(x, y, nm) for (c, r, imp, z, nm, x, y) in places if c in (P_SUBURB, P_NEIGHBOURHOOD)]
    towns = [(x, y, nm) for (c, r, imp, z, nm, x, y) in places if c in (P_CITY, P_TOWN)]
    grid = {}
    G = 2000 / mpu
    for h in hoods:
        grid.setdefault((int(h[0] // G), int(h[1] // G)), []).append(h)
    town_x = np.array([h[0] for h in towns], float)
    town_y = np.array([h[1] for h in towns], float)

    def nearest_town(x, y, own=None, default=''):
        if not towns:
            return default
        d = (town_x - x) ** 2 + (town_y - y) ** 2
        i = int(np.argmin(d))
        if towns[i][2] == own:
            d[i] = np.inf
            i = int(np.argmin(d))
            if not np.isfinite(d[i]):
                return default
        return towns[i][2]

    def near(x, y, own=None):
        best, bd = None, (2500 / mpu) ** 2
        gx, gy = int(x // G), int(y // G)
        for dx in (-1, 0, 1):
            for dy in (-1, 0, 1):
                for h in grid.get((gx + dx, gy + dy), ()):
                    d = (h[0] - x) ** 2 + (h[1] - y) ** 2
                    if d < bd and h[2] != own:
                        best, bd = h[2], d
        if best:
            return best
        return nearest_town(x, y, own)

    units = 1 if 'us' in regs[0][4] else 0   # miles in the US, kilometres elsewhere

    # ---- trails and camps (read once, like the rest)
    tcache = cache.replace('.pickle', '-trails.pickle')
    td = None
    if os.path.exists(tcache):
        with open(tcache, 'rb') as f:
            td = pickle.load(f)
        if td.get('stamp') != stamp:
            td = None
    if td is None:
        td = dict(stamp=stamp, routes=[], paths=[], camps=[], heads=[], parking=[])
        for path in paths:
            print('  reading the trails in %s' % os.path.basename(path), flush=True)
            read_trails(path, box, td)
        with open(tcache, 'wb') as f:
            pickle.dump(td, f, protocol=4)
    t0 = time.time()
    trails = make_trails(td, L, lgeom, rd.areas, agoem_raw, near, units, wbox)
    nt = sum(tr['kind'] != TK_CAMP for tr in trails)
    print('  %d trails (%.0f %s), %d camps (%.0fs)' % (nt, sum(tr['length'] for tr in trails) / (1609.344 if units else 1000),
                                                    'mi' if units else 'km', len(trails) - nt, time.time() - t0), flush=True)
    # their lines go into the tiles with the rest
    tl = [tr for tr in trails if tr['kind'] != TK_CAMP]
    if tl:
        L = L + [(L_TRAIL, 0, tr['name'], tr['name'], None) for tr in tl]
        lgeom = np.concatenate([lgeom, np.array([shapely.LineString(tr['path']) for tr in tl], dtype=object)])

    # ---- the tiles, level by level
    os.makedirs(out_root, exist_ok=True)
    tiles = {}   # (t, x, y) -> bytes
    level_info = []
    for li, (t, zmin) in enumerate(levels):
        t0 = time.time()
        span = W32 / (1 << t)
        unit = span / 4096.0
        zmax = levels[li + 1][1] if li + 1 < len(levels) else 99   # the zoom the next level takes over
        zc = zmax - 1 if li == 0 else zmin + 0.5                     # the zoom its content is made for
        tol = (0.4 if li == len(levels) - 1 else 0.5) * 2.0 ** (24 - zc)
        px_area = (2.0 ** (zc - 24)) ** 2           # px^2 per world unit^2 at that zoom
        # a state's levels under zoom 10 cover a lot of ground in a tile: fewer, plainer things, so it fits
        coarse = zc < 10
        px = 2.0 ** (24 - zc)                       # world units per pixel at that zoom

        # lines: merged by class, name and flags, then simplified
        groups = {}
        for i, (c, fl, nm, lab, _) in enumerate(L):
            if LINE_ZOOM.get(c, 99) >= zmax or (c == L_PRIMARY and zc < 8):   # furthest out: highways only
                continue
            gfl = 0 if t <= 11 or c in (L_RAIL, L_SUBWAY, L_RIVER, L_STREAM) else fl   # coarse levels: one line, no bridges
            groups.setdefault((c, gfl, lab if LABEL_ZOOM.get(c, 99) < zmax else ''), []).append(i)
        gkeys = list(groups)
        merged = [shapely.line_merge(shapely.multilinestrings(lgeom[groups[k]])) for k in gkeys]
        merged = shapely.simplify(np.array(merged, dtype=object), tol, preserve_topology=False)
        lparts, lmeta = [], []
        for k, g in zip(gkeys, merged):
            for p in shapely.get_parts(g):
                if p.is_empty or p.length < tol or (coarse and k[0] == L_PRIMARY and p.length < 16 * px):
                    continue
                lparts.append(p)
                lmeta.append(k)
        # areas
        aparts, ameta = [], []
        for i, (c, nm, _, poi, golf) in enumerate(rd.areas):
            if c is None or AREA_ZOOM.get(c, 99) >= zmax:
                continue
            g = agoem_raw[i]
            if g is None or g.is_empty:
                continue
            if g.area * px_area < (6 if c == A_BUILDING else 40 if c in (A_FOREST, A_INDUSTRIAL) and t <= 11 else 10):
                continue
            aparts.append(g)
            ameta.append(c)
        if aparts:
            aparts = list(shapely.simplify(np.array(aparts, dtype=object), tol * (2 if coarse else 1), preserve_topology=True))
        # the tile range
        tx0, ty0 = int(wx0 // span), int(wy0 // span)
        tx1, ty1 = int(wx1 // span), int(wy1 // span)
        nx, ny = tx1 - tx0 + 1, ty1 - ty0 + 1
        ltree = shapely.STRtree(lparts) if lparts else None
        atree = shapely.STRtree(aparts) if aparts else None
        # points (labels), by tile
        labels = {}
        pts = []
        for (c, r, imp, z, nm, x, y) in places:
            if PLACE_ZOOM.get(c, 0) >= zmax or (c == P_TOWN and r >= 4 and zmax <= 11):
                continue
            pts.append((c, r, nm, x, y))
        for (c, nm, x, y, a_m2, ext, golf) in area_labels:
            apx = a_m2 / (mpu * mpu) * px_area
            if apx < 2500:
                continue
            pc = {A_PARK: P_PARK, A_FOREST: P_PARK, A_CEMETERY: P_PARK, A_PITCH: P_POI, A_WATER: P_WATER,
                  A_CAMPUS: P_CAMPUS, A_HOSPITAL: P_CAMPUS, A_AIRPORT: P_AIRPORT}[c]
            r = 3 if pc == P_AIRPORT else max(4, min(12, int(13 - math.log2(max(1, apx / 2500)))))
            pts.append((pc, r, nm, x, y))
        for (lab, r, imp, kind, nm, x, y, ext) in pois:
            if kind == K_AIRPORT:
                pts.append((P_AIRPORT, r, nm, x, y))
            elif kind == K_STATION:
                if zmax > 14.5:
                    pts.append((P_STATION, r, nm, x, y))
            elif poi_zoom(r) < zmax and r <= 13:
                pts.append((P_POI, r, nm, x, y))
        seen_lab = set()
        for (c, r, nm, x, y) in pts:
            tx, ty = int(x // span), int(y // span)
            if not (tx0 <= tx <= tx1 and ty0 <= ty <= ty1):
                continue
            k = (nm, tx, ty, c)
            if k in seen_lab:
                continue
            seen_lab.add(k)
            q = quant(np.array([[x, y]]), tx * span, ty * span, unit)
            body = bytearray()
            enc_pts(body, q)
            labels.setdefault((tx, ty), []).append(((300 + r, c), drop_priority(c, r), c, min(15, r) << 4, nm, body))
        # trail and camp markers: the point, then the trail's number in trails.dat (to tap)
        for i, tr in enumerate(trails):
            c = P_CAMP if tr['kind'] == TK_CAMP else P_TRAIL
            if marker_zoom(c, tr['rank']) >= zmax:
                continue
            x, y = tr['path'][0]
            tx, ty = int(x // span), int(y // span)
            if not (tx0 <= tx <= tx1 and ty0 <= ty <= ty1):
                continue
            body = bytearray()
            enc_pts(body, quant(np.array([[x, y]]), tx * span, ty * span, unit))
            uv(body, i)
            labels.setdefault((tx, ty), []).append(((290 + tr['rank'], c), drop_priority(c), c, tr['rank'] << 4, tr['name'], body))
        # the tiles, a few rows at a time (in worker processes for a big pack: they share LV by fork)
        global LV
        LV = dict(span=span, unit=unit, tx0=tx0, tx1=tx1, ltree=ltree, lparts=lparts, lmeta=lmeta,
                  atree=atree, aparts=aparts, ameta=ameta, labels=labels)
        rows = list(range(ty0, ty1 + 1))
        chunks = [rows[i:i + 4] for i in range(0, len(rows), 4)]
        sizes, dropped = [], 0
        pool = multiprocessing.get_context('fork').Pool(jobs) if jobs > 1 and len(chunks) > 1 else None
        for got, d in (pool.imap_unordered(tile_rows, chunks) if pool else map(tile_rows, chunks)):
            dropped += d
            for (tx, ty), data in got.items():
                tiles[(t, tx, ty)] = data
                sizes.append(len(data))
        if pool:
            pool.close()
            pool.join()
        LV = None
        level_info.append((t, zmin, tx0, ty0, nx, ny))
        sizes.sort()
        print('  zoom %2d: %3d tiles, %6.1f KB, biggest %5.1f KB, median %4.1f KB%s (%.0fs)' % (
            t, len(sizes), sum(sizes) / 1024, sizes[-1] / 1024 if sizes else 0, sizes[len(sizes) // 2] / 1024 if sizes else 0,
            ', %d features dropped to fit' % dropped if dropped else '', time.time() - t0), flush=True)

    # ---- map.tdm
    cxw, cyw = merc(lon, lat)
    nm = name.encode('latin-1', 'replace')[:27]
    hdr = struct.pack('<IHBB4I2IHH28s', 0x314D4454, 1, len(levels), units, int(wx0), int(wy0), int(wx1), int(wy1),
                      int(cxw), int(cyw), int(open_zoom * 256), 0, nm)
    assert len(hdr) == 64
    table_off = 64 + 16 * len(levels)
    lev = bytearray()
    tables = []
    off = table_off
    for (t, zmin, tx0, ty0, nx, ny) in level_info:
        lev += struct.pack('<BBHHHHHI', t, zmin, tx0, ty0, nx, ny, 0, off)
        tables.append((t, tx0, ty0, nx, ny, off))
        off += nx * ny * 8
    blob = bytearray()
    tab = bytearray()
    for (t, tx0, ty0, nx, ny, _) in tables:
        for ty in range(ty0, ty0 + ny):
            for tx in range(tx0, tx0 + nx):
                d = tiles.get((t, tx, ty))
                if d:
                    tab += struct.pack('<II', off + len(blob), len(d))
                    blob += d
                else:
                    tab += struct.pack('<II', 0, 0)
    with open(os.path.join(out_root, 'map.tdm'), 'wb') as f:
        f.write(hdr + lev + tab + blob)

    # ---- search
    recs = []    # kind, importance, zoom, name, x, y, detail

    def fit_zoom(ext):
        if ext <= 0:
            return 17
        return int(max(12, min(17, math.floor(math.log2(260.0 / ext) + 24))))

    region_name = regs[0][2]
    for (c, r, imp, z, nm, x, y) in places:
        if c in (P_CITY, P_TOWN):
            det = region_name
        else:   # a neighbourhood: the town it is in (the nearest one)
            det = nearest_town(x, y, nm, region_name)
        recs.append((K_PLACE, imp, z, nm, x, y, det))
    for (c, nm, x, y, a_m2, ext, golf) in area_labels:
        kind = {A_PARK: K_PARK, A_FOREST: K_PARK, A_CEMETERY: K_PARK, A_WATER: K_WATER, A_CAMPUS: K_CAMPUS,
                A_HOSPITAL: K_CAMPUS, A_AIRPORT: K_AIRPORT, A_PITCH: K_POI}[c]
        what = {A_PARK: 'Golf course' if golf else 'Park', A_FOREST: 'Woods', A_CEMETERY: 'Cemetery', A_WATER: 'Water',
                A_CAMPUS: 'Campus', A_HOSPITAL: 'Hospital', A_AIRPORT: 'Airport', A_PITCH: 'Sports'}[c]
        imp = int(max(110, min(205, 100 + 12 * math.log2(max(1, a_m2 / 1000)))))
        if c == A_AIRPORT:
            imp = 215
        h = near(x, y)
        recs.append((kind, imp, fit_zoom(ext), nm, x, y, what + (' \xb7 ' + h if h else '')))
    named_area = {(r[3], round(r[4] / (300 / mpu)), round(r[5] / (300 / mpu))) for r in recs}
    for (lab, r, imp, kind, nm, x, y, ext) in pois:
        if (nm, round(x / (300 / mpu)), round(y / (300 / mpu))) in named_area:
            continue
        h = near(x, y)
        recs.append((kind, imp, fit_zoom(ext) if ext else 17, nm, x, y, lab + (' \xb7 ' + h if h else '')))
    # trails and camps: where they start (the Cardputer finds the trail by that, to show it)
    for tr in trails:
        p = tr['path']
        ext = float(max(np.ptp(p[:, 0]), np.ptp(p[:, 1]))) if len(p) > 1 else 0
        camp = tr['kind'] == TK_CAMP
        imp = 165 if camp else 150 + min(40, int(tr['length'] / 500))
        recs.append((K_CAMP if camp else K_TRAIL, imp, fit_zoom(ext) if ext else 16, tr['name'], float(p[0][0]), float(p[0][1]),
                     tr['what'] + (' \xb7 ' + tr['detail'] if tr['detail'] else '')))
    # streets: one record per name for each 2 km stretch, at the middle of its longest piece there
    by_name = {}
    for i, (c, fl, nm, lab, _) in enumerate(L):
        if nm and c in STREET_IMPORTANCE:
            by_name.setdefault(nm, []).append(i)
    for nm, ids in by_name.items():
        ml = shapely.line_merge(shapely.multilinestrings(lgeom[ids]))
        best = {}
        top = max(L[i][0] for i in ids)
        for p in shapely.get_parts(ml):
            mid = p.interpolate(0.5, normalized=True)
            if not wbox.contains(mid):
                continue
            k = (int(mid.x // G), int(mid.y // G))
            if k not in best or p.length > best[k][0]:
                best[k] = (p.length, mid.x, mid.y)
        for k, (ln, x, y) in sorted(best.items(), key=lambda kv: -kv[1][0])[:None if region else 8]:
            h = near(x, y)
            imp = STREET_IMPORTANCE[top] + min(10, int(ln * mpu / 500))
            recs.append((K_STREET, imp, 16 if top < L_PRIMARY else 15, nm, x, y, h))
    # write
    names = bytearray()
    wl = []
    for (kind, imp, z, nm, x, y, det) in recs:
        if not (wx0 <= x <= wx1 and wy0 <= y <= wy1):
            continue
        off = len(names)
        n = nm.encode('latin-1', 'replace')[:255]
        d = det.encode('latin-1', 'replace')[:255]
        names += struct.pack('<BBBBIIB', kind, min(255, imp), z, len(n), int(x), int(y), len(d)) + n + d
        for w in words(nm):
            k = w.encode('ascii', 'ignore')[:10]
            wl.append((k, -imp, kind, int(x) >> 16, int(y) >> 16, off))
    wl.sort()
    idx = bytearray()
    for (k, nimp, kind, cx, cy, off) in wl:
        idx += struct.pack('<10sBBHHI', k, -nimp, kind, cx, cy, off)
    open(os.path.join(out_root, 'names.dat'), 'wb').write(names)
    open(os.path.join(out_root, 'words.idx'), 'wb').write(idx)
    write_trails(os.path.join(out_root, 'trails.dat'), trails)
    with open(os.path.join(out_root, 'info.txt'), 'w') as f:
        f.write('name=%s\nregion=%s\ncenter=%.5f,%.5f\n%s\nunits=%s\nbuilt=%s\n'
                'source=OpenStreetMap contributors (ODbL), via Geofabrik\n' % (
                    name, ', '.join(r[2] for r in regs), lat, lon, 'area=all of %s' % region if region else 'radius=%g km' % radius,
                    'imperial' if units else 'metric', datetime.date.today().isoformat()))
    total = sum(os.path.getsize(os.path.join(out_root, f)) for f in os.listdir(out_root))
    print('  %d search records, %d words; pack %.1f MB in %s (%.0fs)' % (len(recs), len(wl), total / 1e6, out_root, time.time() - t_start))


def main():
    ap = argparse.ArgumentParser(description='Build a TinyDeck Maps city pack from OpenStreetMap.')
    ap.add_argument('city', nargs='?', help='a city or a whole region from --list')
    ap.add_argument('--list', action='store_true', help='the cities and regions it knows')
    ap.add_argument('--region', help='a whole Geofabrik extract (us/georgia), with --name and --center')
    ap.add_argument('--name', help='the name on the deck')
    ap.add_argument('--center', help='lat,lon')
    ap.add_argument('--radius', type=float, help='km around the centre')
    ap.add_argument('--buildings', action='store_true', help='draw building footprints at street zoom')
    ap.add_argument('--out', default=os.path.join(APP, 'release', 'sdcard', 'maps'), help='where packs go')
    ap.add_argument('--jobs', type=int, default=min(8, os.cpu_count() or 1), help='processes making tiles')
    a = ap.parse_args()
    if a.list:
        for k, (n, la, lo, r) in sorted(CITIES.items()):
            print('  %-16s %-16s %8.4f %9.4f  %2d km' % (k, n, la, lo, r))
        for k, (n, rid, la, lo, z) in sorted(REGIONS.items()):
            print('  %-16s %-16s %8.4f %9.4f  all of %s' % (k, n, la, lo, rid))
        return
    k = (a.city or '').lower().replace(' ', '-')
    if k in REGIONS or a.region:
        name, rid, lat, lon, z = REGIONS[k] if k in REGIONS else (a.name, a.region, None, None, 9)
        if a.center:
            lat, lon = (float(v) for v in a.center.split(','))
        if not (name and lat is not None):
            ap.error('--region needs --name and --center (where it opens)')
        name = a.name or name
        build(name, lat, lon, None, a.buildings, os.path.join(a.out, name), region=rid, open_zoom=z, jobs=a.jobs)
        return
    if a.city:
        k = a.city.lower().replace(' ', '-')
        if k not in CITIES:
            sys.exit('unknown city %r (see --list, or give --name and --center)' % a.city)
        name, lat, lon, r = CITIES[k]
    else:
        if not (a.name and a.center):
            ap.error('give a city from --list, or --name and --center')
        name, r = a.name, 12
        lat, lon = (float(v) for v in a.center.split(','))
    name = a.name or name
    r = a.radius or r
    build(name, lat, lon, r, a.buildings, os.path.join(a.out, name), jobs=a.jobs)


if __name__ == '__main__':
    main()
