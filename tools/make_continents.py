"""Draws the big picture: one map file for each continent, for meshable.org to host.

    python tools/make_continents.py --data DIR --output DIR [--only Europe] [--deepest 8]
    python tools/make_continents.py --output DIR --publish

`--data` holds the GeoJSON files named in LAYERS from Natural Earth
(github.com/nvkelso/natural-earth-vector, folder geojson, and the shape file of
the detailed North American roads, 10m_cultural). Natural Earth is in the public
domain: no permission and no credit is needed; it is named all the same.

Every file has the whole world at zoom steps 0 to 4 and its continent down to
`--deepest`. The tiles are PNG with one palette, in a PMTiles archive, which
every Meshable device since v0.1.255 shows from an SD card. Needs cairocffi,
numpy, shapely, pyshp and pmtiles; not part of the website or of a build.
"""
import argparse
import json
import math
import multiprocessing
import struct
import sys
import time
import zlib
from pathlib import Path

TILE, META, WORLD = 256, 8, 4  # pixels; tiles drawn at once per side; the world goes this deep
CONTINENTS = ('North America', 'South America', 'Europe', 'Africa', 'Asia', 'Oceania', 'Antarctica')
# Islands Natural Earth counts to no continent.
SEAS = {'Maldives': 'Asia', 'Clipperton Island': 'North America',
        'South Georgia and the Islands': 'South America', 'Heard Island and McDonald Islands': 'Oceania',
        'French Southern and Antarctic Lands': 'Antarctica'}
# As on the website and on the device (backend/app/static/map-tiles.js, dark).
STYLE = {'land': '#101a22', 'town': '#24343f', 'ice': '#33505f', 'water': '#1c587a', 'river': '#2a7299',
         'motorway': '#f58b5c', 'main': '#f3c25b', 'road': '#8f9ba4', 'street': '#4c5b67', 'rail': '#6f6690',
         'park': '#1b4432', 'peak': '#d9b48c', 'air': '#b4c2ff', 'border': '#c79be0', 'state': '#6d5a86', 'text': '#eef4f6', 'small': '#a9bcc8', 'wet': '#8fd0f0'}
LAYERS = ('ne_10m_land', 'ne_10m_minor_islands', 'ne_10m_lakes', 'ne_10m_lakes_north_america', 'ne_10m_lakes_europe',
          'ne_10m_rivers_lake_centerlines', 'ne_10m_rivers_north_america', 'ne_10m_rivers_europe',
          'ne_10m_glaciated_areas', 'ne_10m_urban_areas', 'ne_10m_admin_0_boundary_lines_land',
          'ne_10m_admin_1_states_provinces_lines', 'ne_10m_admin_0_countries', 'ne_10m_roads', 'ne_10m_railroads',
          'ne_10m_populated_places', 'ne_10m_geography_marine_polys', 'ne_10m_geography_regions_polys',
          'ne_10m_admin_1_label_points_details', 'ne_10m_roads_north_america', 'ne_10m_airports',
          'ne_10m_geography_regions_elevation_points', 'ne_10m_parks_and_protected_lands_area')


def rgb(text):
    return tuple(int(text[i:i + 2], 16) for i in (1, 3, 5))


def palette():
    """The style's colours and the steps between those that meet: 64 at most."""
    out = [rgb(c) for c in STYLE.values()]

    def add(a, b, *weights):
        for w in weights:
            c = tuple(round(x + (y - x) * w) for x, y in zip(rgb(STYLE[a]), rgb(STYLE[b])))
            if c not in out and len(out) < 64:
                out.append(c)
    for over in ('text', 'small', 'main', 'motorway', 'border', 'water'):
        add('land', over, .35, .65)
    for under, over in (('water', 'text'), ('water', 'wet'), ('land', 'road'), ('land', 'street'), ('land', 'state'),
                        ('land', 'river'), ('land', 'rail'), ('land', 'ice'), ('ice', 'text'), ('town', 'text'),
                        ('town', 'main'), ('water', 'main'), ('water', 'border'), ('land', 'peak'), ('land', 'air'),
                        ('park', 'text'), ('park', 'road')):
        add(under, over, .5)
    return out


def mercator(points):
    import numpy as np
    a = np.asarray(points, dtype=np.float64)[:, :2]
    s = np.sin(np.radians(np.clip(a[:, 1], -85.0511, 85.0511)))
    return np.stack([(a[:, 0] + 180) / 360, .5 - np.log((1 + s) / (1 - s)) / (4 * math.pi)], axis=1)


class Source:
    """Natural Earth's layers, on the web's map: x and y from 0 to 1."""

    def __init__(self, folder):
        self.folder = Path(folder)

    def features(self, name):
        if name == 'ne_10m_roads_north_america':
            import shapefile
            for s in shapefile.Reader(str(self.folder / name)).iterShapeRecords():
                g = s.shape.__geo_interface__
                yield s.record.as_dict(), g['type'], g['coordinates']
            return
        for f in json.loads((self.folder / (name + '.geojson')).read_text(encoding='utf-8'))['features']:
            if f['geometry']:
                yield f['properties'], f['geometry']['type'], f['geometry']['coordinates']

    def shapes(self, name):
        """(properties, shapely geometry) with every point projected."""
        from shapely.geometry import LineString, MultiLineString, MultiPolygon, Polygon
        for properties, kind, c in self.features(name):
            if kind == 'LineString':
                g = LineString(mercator(c)) if len(c) > 1 else None
            elif kind == 'MultiLineString':
                g = MultiLineString([mercator(p) for p in c if len(p) > 1])
            elif kind == 'Polygon':
                g = Polygon(mercator(c[0]), [mercator(r) for r in c[1:]])
            elif kind == 'MultiPolygon':
                g = MultiPolygon([(mercator(p[0]), [mercator(r) for r in p[1:]]) for p in c])
            else:
                continue
            if g is not None and not g.is_empty:
                yield properties, g


def titled(text):
    """'GULF OF ALASKA' as people write it."""
    words = str(text or '').title().split()
    return ' '.join(w.lower() if i and w in ('Of', 'The', 'And', 'De', 'Du', 'Da', 'Do', 'Des', 'La', 'Del') else w
                    for i, w in enumerate(words))


def value(p, *names, other=99.):
    for n in names:
        v = p.get(n)
        if v not in (None, ''):
            return float(v)
    return other


def collect(folder):
    """What is drawn, layer by layer: [(style, first zoom, geometry)], and the names."""
    src = Source(folder)
    areas = {'land': [], 'park': [], 'town': [], 'ice': [], 'lake': []}
    lines = {k: [] for k in ('river', 'state', 'border', 'rail', 'street', 'road', 'main', 'motorway')}
    for name in ('ne_10m_land', 'ne_10m_minor_islands'):
        areas['land'] += [(0 if name.endswith('land') else 6, g) for _, g in src.shapes(name)]
    areas['ice'] = [(2, g) for _, g in src.shapes('ne_10m_glaciated_areas')]
    areas['park'] = [(5, g) for _, g in src.shapes('ne_10m_parks_and_protected_lands_area')]  # the United States only
    areas['town'] = [(max(5, value(p, 'min_zoom')), g) for p, g in src.shapes('ne_10m_urban_areas')]
    for name in ('ne_10m_lakes', 'ne_10m_lakes_north_america', 'ne_10m_lakes_europe'):
        areas['lake'] += [(value(p, 'min_zoom', 'scalerank') - 1, g) for p, g in src.shapes(name)]
    for name in ('ne_10m_rivers_lake_centerlines', 'ne_10m_rivers_north_america', 'ne_10m_rivers_europe'):
        lines['river'] += [(value(p, 'min_zoom', 'scalerank') - .5, g) for p, g in src.shapes(name)
                           if p.get('featurecla') != 'Lake Centerline']
    lines['border'] = [(0, g) for _, g in src.shapes('ne_10m_admin_0_boundary_lines_land')]
    lines['state'] = [(max(3, value(p, 'MIN_ZOOM', 'min_zoom') - 2.5), g)
                      for p, g in src.shapes('ne_10m_admin_1_states_provinces_lines')]
    lines['rail'] = [(max(7, value(p, 'scalerank') - 1), g) for p, g in src.shapes('ne_10m_railroads')]
    for p, g in src.shapes('ne_10m_roads'):
        kind, first = p.get('type'), value(p, 'min_zoom')
        if 'Ferry' in str(kind) or p.get('continent') == 'North America':
            continue
        style = 'motorway' if p.get('expressway') and kind != 'Road' else 'main' if kind in ('Major Highway', 'Beltway', 'Bypass') \
            else 'road' if kind == 'Secondary Highway' or first <= 6 else 'street'
        lines[style].append((max(5 if style == 'motorway' else 6, first), g))
    for p, g in src.shapes('ne_10m_roads_north_america'):
        kind, rank = p['type'], value(p, 'scalerank')
        if kind in ('Ferry', 'Winter', 'Trail'):
            continue
        style = 'motorway' if kind in ('Freeway', 'Tollway') else 'main' if kind == 'Primary' or p['class'] == 'Interstate' \
            else 'road' if p['class'] == 'Federal' or kind == 'Secondary' else 'street'
        lines[style].append(({'motorway': 5, 'main': 6, 'road': 7, 'street': 8}[style] if rank > 6 else 5, g))

    # Names: (first zoom, weight, x, y, text, size by zoom, colour, dot)
    names = []

    def place(first, weight, lon, lat, text, sizes, colour, dot=0, last=99):
        if text and abs(lat) < 84:
            (x, y), = mercator([(lon, lat)])
            names.append((first, weight, x, y, str(text), sizes, colour, dot, last))
    for p, g in src.shapes('ne_10m_admin_0_countries'):
        rank, small = value(p, 'LABELRANK'), g.area < 2e-6  # Luxembourg is 5e-6, the Vatican 1e-9
        place(max(1.5, value(p, 'MIN_LABEL') - .3) + 2 * small, rank - (0 if small else 20), p['LABEL_X'], p['LABEL_Y'],
              p.get('NAME_EN') or p['NAME'], (9, 9, 9, 9, 10, 10, 11, 12) if small else (10, 11, 12, 13, 15, 17, 19),
              'border', last=99 if small else 6.5)
    for p, _, c in src.features('ne_10m_admin_1_label_points_details'):
        rank = value(p, 'scalerank')
        if p.get('type_en') in (None, 'Water body'):
            continue
        place(max(4, value(p, 'min_label', 'min_zoom') + .2), rank - 5, c[0], c[1], p.get('name_en') or p.get('name'),
              (0, 0, 0, 10, 10, 11, 12, 13, 14), 'state', last=7.5)
    for p, _, c in src.features('ne_10m_populated_places'):
        rank, people = value(p, 'SCALERANK'), max(0., value(p, 'POP_MAX', other=0))
        capital = p['FEATURECLA'].startswith('Admin-0 capital')
        first = max(2.6, value(p, 'MIN_ZOOM', 'min_zoom') - (.8 if capital else .3))
        big = people > 1e6 or capital
        place(first, rank - (3 if capital else 0) - math.log10(people + 10) / 10, c[0], c[1],
              p.get('NAME_EN') or p['NAMEASCII'], (9, 9, 10, 11, 12, 13, 14, 15, 16) if big else (0, 0, 0, 9, 10, 10, 11, 12, 13),
              'text' if big or rank < 5 else 'small', 2 if capital else 1)
    # Landmarks: a triangle for a peak, a plane for an airport, and parks.
    for p, _, c in src.features('ne_10m_geography_regions_elevation_points'):
        if p['featurecla'] in ('mountain', 'pass', 'cape') and (p.get('name_en') or p['name']):
            high = f" {p['elevation']} m" if p.get('elevation') and p['featurecla'] != 'cape' else ''
            place(max(4.5, value(p, 'min_zoom') - .7), value(p, 'scalerank') + 1.5, c[0], c[1],
                  (p.get('name_en') or p['name']) + high, (0, 0, 0, 0, 10, 10, 11, 11, 12), 'peak', 3)
    for p, _, c in src.features('ne_10m_airports'):
        rank = value(p, 'scalerank')
        if 'spaceport' not in p['type'] and p.get('iata_code'):
            place(6 if rank < 4 else 7 if rank < 7 else 7.5, rank + 3, c[0], c[1], p['iata_code'],
                  (0, 0, 0, 0, 0, 0, 10, 10, 11), 'air', 4)
    for p, g in src.shapes('ne_10m_parks_and_protected_lands_area'):
        at = g.representative_point()
        names.append((6.5, value(p, 'scalerank') + 2.5, at.x, at.y, p['unit_name'].replace(' NP', ' National Park').replace('& PRES', ''),
                      (0, 0, 0, 0, 0, 0, 10, 10, 11), 'small', 0, 99))
    for p, g in src.shapes('ne_10m_geography_marine_polys'):
        at = g.representative_point()
        first, rank = max(1, value(p, 'min_label', 'scalerank')), value(p, 'scalerank')
        names.append((first, rank - 8 if rank < 4 else rank + 1, at.x, at.y, titled(p.get('name_en') or p.get('name')),
                      (10, 11, 12, 13, 14, 14, 14, 14, 14), 'wet', 0, 99))
    for p, g in src.shapes('ne_10m_geography_regions_polys'):
        kind = p.get('FEATURECLA') or p.get('featurecla')
        if kind in ('Range/mtn', 'Desert', 'Island', 'Island group', 'Peninsula', 'Plateau', 'Basin'):
            at = g.representative_point()
            names.append((max(4, value(p, 'MIN_LABEL', 'min_label', 'SCALERANK', 'scalerank')), value(p, 'SCALERANK', 'scalerank') + 1,
                          at.x, at.y, titled(p.get('NAME_EN') or p.get('name_en') or p.get('NAME')),
                          (0, 0, 0, 0, 10, 10, 11, 11, 12), 'small', 0, 99))
    return areas, lines, [n for n in names if n[4]]


def continents(folder):
    """Each continent as one shape, for choosing its tiles."""
    from shapely.geometry import box
    from shapely.ops import unary_union
    parts = {c: [] for c in CONTINENTS}
    east = box(((60 + 180) / 360), 0, 1, 1)
    for p, g in Source(folder).shapes('ne_10m_admin_0_countries'):
        g = g.buffer(0)
        home = p['CONTINENT']
        home = SEAS.get(p['ADMIN'], 'Africa') if home not in parts else home
        for part in getattr(g, 'geoms', [g]):
            lon, lat = part.centroid.x * 360 - 180, math.degrees(math.atan(math.sinh(math.pi * (1 - 2 * part.centroid.y))))
            where = home
            if home == 'Europe' and lon > 40 and p['ADMIN'] == 'Russia':  # split at the Ural
                parts['Asia'].append(part.intersection(east))
                parts['Europe'].append(part.difference(east))
                continue
            if home == 'Europe' and p['ADMIN'] == 'Russia' and lon < -160:
                where = 'Asia'
            elif home == 'Europe' and lon < -40 and lat < 8:
                where = 'South America'
            elif home == 'Europe' and lon < -50 and p['ADMIN'] == 'France':
                where = 'North America'
            elif home == 'Europe' and lat < 0:
                where = 'Africa'
            parts[where].append(part)
    return {c: unary_union([p for p in v if not p.is_empty]) for c, v in parts.items()}


def wanted_tiles(shape, deepest):
    """{(z, x, y)}: the world to step 4, then every tile with land of the continent and some sea."""
    from shapely.geometry import box
    from shapely.prepared import prep
    out = {(z, x, y) for z in range(WORLD + 1) for x in range(2 ** z) for y in range(2 ** z)}
    around = [(z, x, y) for z, x, y in out if z == WORLD]
    for z in range(WORLD + 1, deepest + 1):
        n = 2 ** z
        near = prep(shape.simplify(.2 / n).buffer(.35 / n))
        next_ = []
        for _, x, y in around:
            for dx in (0, 1):
                for dy in (0, 1):
                    a, b = 2 * x + dx, 2 * y + dy
                    if near.intersects(box(a / n, b / n, (a + 1) / n, (b + 1) / n)):
                        next_.append((z, a, b))
        out.update(next_)
        around = next_
    return out


# ---- drawing --------------------------------------------------------------------------
class Painter:
    WIDTH = {'river': (.7, .8, .9, 1.1, 1.3), 'state': (.8, .8, .9, 1, 1.1), 'border': (1.1, 1.2, 1.4, 1.6, 1.8),
             'rail': (.7, .7, .8, .9, 1), 'street': (.6, .6, .7, .9, 1.1), 'road': (.7, .8, .9, 1.2, 1.5),
             'main': (.8, .9, 1.2, 1.6, 2), 'motorway': (.9, 1.1, 1.5, 2, 2.5)}

    def __init__(self, areas, lines, names):
        self.areas, self.lines, self.names = areas, lines, names
        self.ready = None
        import numpy as np
        colours = np.array(palette(), dtype=np.int32)
        r, g, b = np.meshgrid(*[np.arange(32) * 8 + 4] * 3, indexing='ij')
        far = sum(w * (c[..., None] - colours[None, None, None, :, i]) ** 2
                  for i, (w, c) in enumerate(((3, r), (6, g), (1, b))))
        self.near = far.argmin(axis=-1).astype(np.uint8)
        for i in reversed(range(len(STYLE))):  # the style's own colours stay exactly what they are
            c = colours[i] >> 3
            self.near[c[0], c[1], c[2]] = i

    def prepare(self, z):
        """The shapes of one zoom step, simplified to what a pixel can show."""
        from shapely import STRtree
        self.ready, self.zoom = {}, z
        size = TILE * 2 ** z
        for kind, group in (*self.areas.items(), *self.lines.items()):
            shapes = []
            for first, g in group:
                if first > z + .01:
                    continue
                g = g.simplify(.35 / size, preserve_topology=False)
                if not g.is_empty:
                    shapes.append(g)
            self.ready[kind] = (shapes, STRtree(shapes))
        self.words = self.place_names(z, size)

    def place_names(self, z, size):
        """Names that fit, the important ones first, none over another, for the whole step."""
        import cairocffi as cairo
        c = cairo.Context(cairo.ImageSurface(cairo.FORMAT_ARGB32, 8, 8))
        taken, out = {}, []
        for first, _, x, y, text, sizes, colour, dot, last in sorted(self.names, key=lambda n: n[1]):
            points = sizes[min(z, len(sizes) - 1)]
            if first > z + .5 or z > last or not points:
                continue
            c.select_font_face('Inter', cairo.FONT_SLANT_ITALIC if colour == 'wet' else cairo.FONT_SLANT_NORMAL,
                               cairo.FONT_WEIGHT_BOLD if colour in ('text', 'border') else cairo.FONT_WEIGHT_NORMAL)
            c.set_font_size(points)
            w = c.text_extents(text)[4]
            px, py = x * size, y * size
            left = px + (5 if dot < 3 else 8) if dot else px - w / 2
            box = (left - 4, py - points * .7 - 2, left + w + 4, py + points * .7 + 2)
            if dot:
                box = (min(box[0], px - (4 if dot < 3 else 8)), *box[1:])
            cells = [(i, k) for i in range(int(box[0] // 128), int(box[2] // 128) + 1)
                     for k in range(int(box[1] // 128), int(box[3] // 128) + 1)]
            if any(box[0] < t[2] and t[0] < box[2] and box[1] < t[3] and t[1] < box[3]
                   for cell in cells for t in taken.get(cell, ())):
                continue
            for cell in cells:
                taken.setdefault(cell, []).append(box)
            out.append((box, left, py + points * .35, px, py, text, points, colour, dot))
        return out

    def sheet(self, x0, y0, side):
        """`side` tiles squared from tile x0, y0 on: palette numbers."""
        import cairocffi as cairo
        import numpy as np
        from shapely.geometry import box
        z, edge = self.zoom, side * TILE
        size = TILE * 2 ** z
        surface = cairo.ImageSurface(cairo.FORMAT_RGB24, edge, edge)
        c = cairo.Context(surface)

        def ink(name):
            c.set_source_rgb(*(v / 255 for v in rgb(STYLE[name])))
        ink('water')
        c.paint()
        left, top = x0 * TILE, y0 * TILE
        c.translate(-left, -top)
        c.set_line_join(cairo.LINE_JOIN_ROUND)
        c.set_line_cap(cairo.LINE_CAP_ROUND)
        view = box((left - 8) / size, (top - 8) / size, (left + edge + 8) / size, (top + edge + 8) / size)

        def trace(points, closed):
            it = iter(np.asarray(points) * size)
            c.move_to(*next(it))
            for p in it:
                c.line_to(*p)
            if closed:
                c.close_path()

        def parts(kind):
            shapes, tree = self.ready[kind]
            for i in sorted(tree.query(view)):
                g = shapes[i]
                if g.length * size > 4 * edge:  # of a whole coast only what is seen
                    g = g.intersection(view) if g.geom_type.endswith('LineString') else g.buffer(0).intersection(view)
                yield from (part for part in getattr(g, 'geoms', [g]) if not part.is_empty)
        for kind, colour in (('land', 'land'), ('park', 'park'), ('town', 'town'), ('ice', 'ice'), ('lake', 'water')):
            ink(colour)
            c.set_fill_rule(cairo.FILL_RULE_EVEN_ODD)
            for g in parts(kind):
                if g.geom_type != 'Polygon':
                    continue
                trace(g.exterior.coords, True)
                for hole in g.interiors:
                    trace(hole.coords, True)
                c.fill()
        step = max(0, min(4, z - 4))
        for kind in ('river', 'state', 'rail', 'street', 'road', 'main', 'motorway', 'border'):
            ink(kind)
            c.set_line_width(self.WIDTH[kind][step])
            c.set_dash([5, 3, 1.5, 3] if kind == 'border' and z > 3 else [3, 2.5] if kind == 'state' else [])
            for g in parts(kind):
                if g.geom_type == 'LineString':
                    trace(g.coords, False)
                    c.stroke()
        c.set_dash([])
        for b, tx, ty, px, py, text, points, colour, dot in self.words:
            if b[2] < left or b[0] > left + edge or b[3] < top or b[1] > top + edge:
                continue
            c.select_font_face('Inter', cairo.FONT_SLANT_ITALIC if colour == 'wet' else cairo.FONT_SLANT_NORMAL,
                               cairo.FONT_WEIGHT_BOLD if colour in ('text', 'border') else cairo.FONT_WEIGHT_NORMAL)
            c.set_font_size(points)
            if dot == 3:
                for size, tone in ((6.2, 'land'), (4.2, 'peak')):
                    ink(tone)
                    c.move_to(px, py - size)
                    c.line_to(px + size, py + size * .75)
                    c.line_to(px - size, py + size * .75)
                    c.close_path()
                    c.fill()
            elif dot == 4:
                c.save()
                c.translate(px, py)
                for wide, tone in ((3.2, 'land'), (1.5, 'air')):  # a plane from above
                    ink(tone)
                    c.set_line_width(wide)
                    for a, b in (((0, -5), (0, 5)), ((-5, 1), (0, -1.5)), ((5, 1), (0, -1.5)), ((-2, 5), (0, 3.8)), ((2, 5), (0, 3.8))):
                        c.move_to(*a)
                        c.line_to(*b)
                    c.stroke()
                c.restore()
            elif dot:
                ink('land')
                c.arc(px, py, 3.2 + dot * .4, 0, 7)
                c.fill()
                ink('main' if dot > 1 else 'text')
                c.arc(px, py, 1.6 + dot * .4, 0, 7)
                c.fill()
            c.move_to(tx, ty)
            c.text_path(text)
            ink('water' if colour == 'wet' else 'land')
            c.set_line_width(2.6)
            c.stroke_preserve()
            ink('small' if colour == 'state' else colour)
            c.fill()
        pixels = np.frombuffer(bytes(surface.get_data()), np.uint8).reshape(edge, edge, 4)
        return self.near[pixels[..., 2] >> 3, pixels[..., 1] >> 3, pixels[..., 0] >> 3]


def png(pixels, colours):
    """One tile: 1, 2 or 4 bits a pixel where a few colours are enough, else 8."""
    import numpy as np
    used = np.unique(pixels)
    table = np.zeros(256, np.uint8)
    table[used] = np.arange(len(used))
    p = table[pixels]
    bits = next(b for b in (1, 2, 4, 8) if len(used) <= 2 ** b)
    per = 8 // bits
    rows = p.reshape(TILE, TILE // per, per)
    packed = sum(rows[..., i].astype(np.uint8) << (8 - bits * (i + 1)) for i in range(per)).astype(np.uint8)
    best = None
    for kind in (0, 2):  # as they are, or what differs from the line above
        lines = packed if kind == 0 else np.vstack([packed[:1], packed[1:] - packed[:-1]]).astype(np.uint8)
        raw = np.hstack([np.full((TILE, 1), kind, np.uint8), lines]).tobytes()
        z = zlib.compressobj(9, zlib.DEFLATED, 15, 9)
        data = z.compress(raw) + z.flush()
        best = data if best is None or len(data) < len(best) else best

    def chunk(name, data):
        return struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', TILE, TILE, bits, 3, 0, 0, 0))
            + chunk(b'PLTE', b''.join(bytes(colours[i]) for i in used)) + chunk(b'IDAT', best) + chunk(b'IEND', b''))


PAINTER = None


def draw(job):
    z, x0, y0, side, tiles = job
    if PAINTER.ready is None or PAINTER.zoom != z:
        PAINTER.prepare(z)
    sheet, colours = PAINTER.sheet(x0, y0, side), palette()
    return [((z, x, y), png(sheet[(y - y0) * TILE:(y - y0 + 1) * TILE, (x - x0) * TILE:(x - x0 + 1) * TILE], colours))
            for z, x, y in tiles]


def write(path, name, tiles, wanted, deepest):
    """One PMTiles file (version 3), the same picture kept once."""
    from pmtiles.tile import Compression, TileType, zxy_to_tileid
    from pmtiles.writer import Writer
    with open(path, 'wb') as f:
        w = Writer(f)
        for i, t in sorted((zxy_to_tileid(*t), t) for t in wanted):
            w.write_tile(i, tiles[t])
        w.finalize({'tile_type': TileType.PNG, 'tile_compression': Compression.NONE, 'min_zoom': 0, 'max_zoom': deepest,
                    'min_lon_e7': -1800000000, 'min_lat_e7': -850000000, 'max_lon_e7': 1800000000, 'max_lat_e7': 850000000,
                    'center_zoom': 3, 'center_lon_e7': 0, 'center_lat_e7': 0},
                   {'name': name, 'description': 'The big picture, for Meshable devices',
                    'attribution': 'Made with Natural Earth', 'format': 'png'})


def publish(folder):
    """Puts the files where the website gives them out, and says there what they are."""
    import hashlib
    import re
    root = Path(__file__).resolve().parents[1] / 'backend'
    target, table, lines = root / 'continents', root / 'app/application/continents.py', []
    target.mkdir(exist_ok=True)
    for name in CONTINENTS:
        data, file = (folder / (name + '.pmtiles')).read_bytes(), name.lower().replace(' ', '-') + '.pmtiles'
        (target / file).write_bytes(data)
        lines.append(f"    ({name!r}, {file!r}, {len(data)},\n     {hashlib.sha256(data).hexdigest()!r}),\n")
    text = table.read_text(encoding='utf-8')
    text, n = re.subn(r'(# BEGIN CONTINENTS[^\n]*\n).*?(# END CONTINENTS)',
                      lambda m: m[1] + 'CONTINENTS = (\n' + ''.join(lines) + ')\n' + m[2], text, flags=re.S)
    assert n == 1
    table.write_text(text, encoding='utf-8', newline='\n')


def main(argv=None):
    global PAINTER
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--data', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--only', action='append', choices=CONTINENTS)
    parser.add_argument('--deepest', type=int, default=8)
    parser.add_argument('--jobs', type=int, default=multiprocessing.cpu_count())
    parser.add_argument('--publish', action='store_true', help='put the files in --output on the website, and end')
    args = parser.parse_args(argv)
    if args.publish:
        publish(args.output)
        return 0
    if not args.data:
        parser.error('--data is needed')
    args.output.mkdir(parents=True, exist_ok=True)
    began = time.time()
    shapes = continents(args.data)
    wanted = {c: wanted_tiles(shapes[c], min(args.deepest, 6) if c == 'Antarctica' else args.deepest)
              for c in args.only or CONTINENTS}
    PAINTER = Painter(*collect(args.data))
    print(f'read and sorted in {time.time() - began:.0f} s', flush=True)
    everything, tiles = sorted(set().union(*wanted.values())), {}
    for z in range(args.deepest + 1):
        sheets = {}
        side = min(META, 2 ** z)
        for t in everything:
            if t[0] == z:
                sheets.setdefault((t[1] // side * side, t[2] // side * side), []).append(t)
        PAINTER.prepare(z)  # once, before the workers copy it
        with multiprocessing.get_context('fork').Pool(args.jobs) as pool:
            for part in pool.imap_unordered(draw, [(z, x, y, side, t) for (x, y), t in sheets.items()], chunksize=2):
                tiles.update(part)
        done = [len(v) for t, v in tiles.items() if t[0] == z]
        assert len(done) == sum(t[0] == z for t in everything)
        print(f'step {z}: {len(done)} tiles, {sum(done) / 1e6:.1f} MB, {time.time() - began:.0f} s', flush=True)
    for c, w in wanted.items():
        path = args.output / (c + '.pmtiles')
        write(path, c, tiles, w, max(t[0] for t in w))
        print(f'{c}: {len(w)} tiles, {path.stat().st_size / 1048576:.1f} MB', flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
