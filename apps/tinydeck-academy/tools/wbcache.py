"""The Wikibooks dump, read once: the text of every page in the main and Wikijunior namespaces,
kept in a pickle next to the dump so the converter can be run again quickly."""
import bz2, os, pickle, sys, time
import xml.etree.ElementTree as ET

NS = '{http://www.mediawiki.org/xml/export-0.11/}'


def texts(dump, cache):
    if os.path.exists(cache) and os.path.getmtime(cache) > os.path.getmtime(dump):
        with open(cache, 'rb') as f:
            return pickle.load(f)
    t0 = time.time()
    out = {}
    with bz2.open(dump, 'rb') as f:
        for ev, el in ET.iterparse(f, events=('end',)):
            if el.tag != NS + 'page':
                continue
            ns = int(el.findtext(NS + 'ns') or '0')
            if ns in (0, 110) and el.find(NS + 'redirect') is None:
                title = (el.findtext(NS + 'title') or '').replace(' ', '_')
                if ns == 110 and title.startswith('Wikijunior:'):
                    title = title[len('Wikijunior:'):]
                rev = el.find(NS + 'revision')
                out[(ns, title)] = (rev.findtext(NS + 'text') if rev is not None else '') or ''
            el.clear()
    with open(cache, 'wb') as f:
        pickle.dump(out, f, protocol=pickle.HIGHEST_PROTOCOL)
    print('dump read: %d pages (%.0f s)' % (len(out), time.time() - t0), file=sys.stderr)
    return out
