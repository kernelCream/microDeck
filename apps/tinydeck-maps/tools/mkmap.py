#!/usr/bin/env python3
"""Builds a TinyDeck Maps pack for a city from OpenStreetMap: vector tiles, a search index, info.

    tools/mkmap.py atlanta                         a city from the list (tools/mkmap.py --list)
    tools/mkmap.py --name Asheville --center 35.595,-82.551 --radius 12
    tools/mkmap.py atlanta --radius 25 --buildings

The OSM data comes from Geofabrik (the state, province or country extracts that cover the city are
downloaded once into microDeck/data/osm). The pack goes to release/sdcard/maps/<Name>/ (map.tdm,
names.dat, words.idx, info.txt); send it to the card with Home's tools/push.py. The format is in
shared/mapfmt.h. Map data (c) OpenStreetMap contributors, ODbL.

Needs pyosmium, shapely and numpy (pip install -r requirements.txt at the top of microDeck).
"""
import argparse, bisect, datetime, json, math, os, pickle, re, struct, sys, time, unicodedata, urllib.request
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
L_STREAM, L_RIVER, L_RUNWAY, L_PATH, L_SERVICE, L_MINOR, L_RAIL, L_SUBWAY, L_TERTIARY, L_SECONDARY, L_PRIMARY, L_LINK, L_TRUNK, L_MOTORWAY = range(32, 46)
P_CITY, P_TOWN, P_SUBURB, P_NEIGHBOURHOOD, P_AIRPORT, P_STATION, P_PARK, P_WATER, P_CAMPUS, P_POI = range(64, 74)
K_STREET, K_PLACE, K_PARK, K_WATER, K_POI, K_STATION, K_AIRPORT, K_CAMPUS = range(8)
FL_BRIDGE, FL_TUNNEL, FL_NAMED = 1, 2, 4

# The levels: (tile zoom, the display zoom it is drawn from). Each is drawn until the next takes over,
# so its tiles are 256 px or more across on screen (never more than 3 x 2 of them cover the CYD), and
# the detailed levels start at their own zoom so a view never pulls in much more than it shows.
LEVELS = [(9, 0), (11, 11), (13, 13), (14, 14), (15, 15), (16, 16)]
# the display zoom each kind of line, area and name appears from (shared/mapstyle.h draws them so)
LINE_ZOOM = {L_MOTORWAY: 0, L_TRUNK: 0, L_PRIMARY: 0, L_RIVER: 0, L_SECONDARY: 11, L_RAIL: 11, L_SUBWAY: 11,
             L_RUNWAY: 11, L_TERTIARY: 13, L_LINK: 13, L_MINOR: 14, L_STREAM: 14, L_SERVICE: 16, L_PATH: 16}
AREA_ZOOM = {A_WATER: 0, A_PARK: 0, A_AIRPORT: 0, A_FOREST: 11, A_APRON: 11, A_CEMETERY: 11, A_CAMPUS: 11,
             A_HOSPITAL: 11, A_INDUSTRIAL: 11, A_GRASS: 15, A_PITCH: 15, A_COMMERCIAL: 15, A_BUILDING: 16}
LABEL_ZOOM = {L_MOTORWAY: 11, L_TRUNK: 11, L_PRIMARY: 13.5, L_SECONDARY: 14.2, L_TERTIARY: 15, L_MINOR: 15.6, L_RIVER: 13,
              L_SERVICE: 17, L_PATH: 17}
PLACE_ZOOM = {P_CITY: 0, P_TOWN: 0, P_SUBURB: 12, P_NEIGHBOURHOOD: 13.5}


def poi_zoom(r):
    """the zoom a point of interest of rank r shows from (shared/maprender.h point_shows)"""
    return 15.2 if r <= 8 else 16.2 if r <= 11 else 17.2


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
    if cls == P_POI:
        return 4
    if cls in (A_INDUSTRIAL, A_CEMETERY, A_FOREST):
        return 3
    if cls in (L_LINK, L_RUNWAY, A_APRON):
        return 2
    if cls in (L_RAIL, L_TERTIARY, A_CAMPUS, A_HOSPITAL):
        return 1
    return 0


# ---------------------------------------------------------------- the pack
def build(name, lat, lon, radius, buildings, out_root):
    t_start = time.time()
    dlat = radius / 111.32
    dlon = radius / (111.32 * math.cos(math.radians(lat)))
    box = shapely.box(lon - dlon, lat - dlat, lon + dlon, lat + dlat)
    regs = regions_for(box)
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
    cache = os.path.join(DATA, 'cache', '%s-%.4f-%.4f-%g%s.pickle' % (re.sub(r'\W+', '_', name.lower()), lat, lon, radius, '-b' if buildings else ''))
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
    wx0, wy1 = merc(lon - dlon, lat - dlat)
    wx1, wy0 = merc(lon + dlon, lat + dlat)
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

    # ---- the tiles, level by level
    os.makedirs(out_root, exist_ok=True)
    tiles = {}   # (t, x, y) -> bytes
    level_info = []
    for li, (t, zmin) in enumerate(LEVELS):
        t0 = time.time()
        span = W32 / (1 << t)
        unit = span / 4096.0
        zmax = LEVELS[li + 1][1] if li + 1 < len(LEVELS) else 99   # the zoom the next level takes over
        zc = 10 if li == 0 else zmin + 0.5                           # the zoom its content is made for
        tol = (0.4 if li == len(LEVELS) - 1 else 0.5) * 2.0 ** (24 - zc)
        px_area = (2.0 ** (zc - 24)) ** 2           # px^2 per world unit^2 at that zoom
        tb = {}

        def builder(tx, ty):
            k = (tx, ty)
            if k not in tb:
                tb[k] = TileBuilder()
            return tb[k]

        # lines: merged by class, name and flags, then simplified
        groups = {}
        for i, (c, fl, nm, lab, _) in enumerate(L):
            if LINE_ZOOM.get(c, 99) >= zmax:
                continue
            gfl = 0 if t <= 11 or c in (L_RAIL, L_SUBWAY, L_RIVER, L_STREAM) else fl   # coarse levels: one line, no bridges
            groups.setdefault((c, gfl, lab if LABEL_ZOOM.get(c, 99) < zmax else ''), []).append(i)
        gkeys = list(groups)
        merged = [shapely.line_merge(shapely.multilinestrings(lgeom[groups[k]])) for k in gkeys]
        merged = shapely.simplify(np.array(merged, dtype=object), tol, preserve_topology=False)
        lparts, lmeta = [], []
        for k, g in zip(gkeys, merged):
            for p in shapely.get_parts(g):
                if p.is_empty or p.length < tol:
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
            aparts = list(shapely.simplify(np.array(aparts, dtype=object), tol, preserve_topology=True))
        # the tile range
        tx0, ty0 = int(wx0 // span), int(wy0 // span)
        tx1, ty1 = int(wx1 // span), int(wy1 // span)
        nx, ny = tx1 - tx0 + 1, ty1 - ty0 + 1
        ltree = shapely.STRtree(lparts) if lparts else None
        atree = shapely.STRtree(aparts) if aparts else None
        m = MARGIN * unit
        for ty in range(ty0, ty1 + 1):
            for tx in range(tx0, tx1 + 1):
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
                            builder(tx, ty).add((c, 0), drop_priority(c), c, 0, '', body)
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
                                builder(tx, ty).add(order, drop_priority(c), c, fl, lab, body)
        # points (labels)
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
            builder(tx, ty).add((300 + r, c), drop_priority(c, r), c, min(15, r) << 4, nm, body)
        # encode
        sizes, dropped = [], 0
        for (tx, ty), b in tb.items():
            data, d = b.encode(MAX_TILE)
            dropped += d
            if len(b.feats):
                tiles[(t, tx, ty)] = data
                sizes.append(len(data))
        level_info.append((t, zmin, tx0, ty0, nx, ny))
        sizes.sort()
        print('  zoom %2d: %3d tiles, %6.1f KB, biggest %5.1f KB, median %4.1f KB%s (%.0fs)' % (
            t, len(sizes), sum(sizes) / 1024, sizes[-1] / 1024 if sizes else 0, sizes[len(sizes) // 2] / 1024 if sizes else 0,
            ', %d features dropped to fit' % dropped if dropped else '', time.time() - t0), flush=True)

    # ---- map.tdm
    units = 1 if 'us' in regs[0][4] else 0   # miles in the US, kilometres elsewhere
    cxw, cyw = merc(lon, lat)
    nm = name.encode('latin-1', 'replace')[:27]
    hdr = struct.pack('<IHBB4I2IHH28s', 0x314D4454, 1, len(LEVELS), units, int(wx0), int(wy0), int(wx1), int(wy1),
                      int(cxw), int(cyw), 13 * 256, 0, nm)
    assert len(hdr) == 64
    table_off = 64 + 16 * len(LEVELS)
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

    hoods = [(x, y, nm) for (c, r, imp, z, nm, x, y) in places if c in (P_SUBURB, P_NEIGHBOURHOOD)]
    towns = [(x, y, nm) for (c, r, imp, z, nm, x, y) in places if c in (P_CITY, P_TOWN)]
    grid = {}
    G = 2000 / mpu
    for h in hoods:
        grid.setdefault((int(h[0] // G), int(h[1] // G)), []).append(h)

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
        bd = 1e30
        for h in towns:
            d = (h[0] - x) ** 2 + (h[1] - y) ** 2
            if d < bd and h[2] != own:
                best, bd = h[2], d
        return best or ''

    def fit_zoom(ext):
        if ext <= 0:
            return 17
        return int(max(12, min(17, math.floor(math.log2(260.0 / ext) + 24))))

    region_name = regs[0][2]
    for (c, r, imp, z, nm, x, y) in places:
        if c in (P_CITY, P_TOWN):
            det = region_name
        else:   # a neighbourhood: the town it is in (the nearest one)
            det, bd = region_name, 1e30
            for h in towns:
                d = (h[0] - x) ** 2 + (h[1] - y) ** 2
                if d < bd and h[2] != nm:
                    det, bd = h[2], d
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
        for k, (ln, x, y) in sorted(best.items(), key=lambda kv: -kv[1][0])[:8]:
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
    with open(os.path.join(out_root, 'info.txt'), 'w') as f:
        f.write('name=%s\nregion=%s\ncenter=%.5f,%.5f\nradius=%g km\nunits=%s\nbuilt=%s\n'
                'source=OpenStreetMap contributors (ODbL), via Geofabrik\n' % (
                    name, ', '.join(r[2] for r in regs), lat, lon, radius, 'imperial' if units else 'metric',
                    datetime.date.today().isoformat()))
    total = sum(os.path.getsize(os.path.join(out_root, f)) for f in os.listdir(out_root))
    print('  %d search records, %d words; pack %.1f MB in %s (%.0fs)' % (len(recs), len(wl), total / 1e6, out_root, time.time() - t_start))


def main():
    ap = argparse.ArgumentParser(description='Build a TinyDeck Maps city pack from OpenStreetMap.')
    ap.add_argument('city', nargs='?', help='a city from --list')
    ap.add_argument('--list', action='store_true', help='the cities it knows')
    ap.add_argument('--name', help='the name on the deck')
    ap.add_argument('--center', help='lat,lon')
    ap.add_argument('--radius', type=float, help='km around the centre')
    ap.add_argument('--buildings', action='store_true', help='draw building footprints at street zoom')
    ap.add_argument('--out', default=os.path.join(APP, 'release', 'sdcard', 'maps'), help='where packs go')
    a = ap.parse_args()
    if a.list:
        for k, (n, la, lo, r) in sorted(CITIES.items()):
            print('  %-16s %-16s %8.4f %9.4f  %2d km' % (k, n, la, lo, r))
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
    build(name, lat, lon, r, a.buildings, os.path.join(a.out, name))


if __name__ == '__main__':
    main()
