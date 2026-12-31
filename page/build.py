#!/usr/bin/env python3
"""
Build the FM-1 pages, each into one file.

    python3 -I page/build.py [--firmware PATH] [--out DIR | --site DIR] [--test-fixture]

  page/assemble.html  ->  build/page/KB × FM-1.html   the kit builder
  page/generate.html  ->  build/page/Frank × FM-1.html   Frank's setup steps and its installer

THE SITE BUILD, --site DIR, writes the same two pages for samplefound.com instead: kb-fm1.html and
frank-fm1.html into DIR, a site's apps/ folder, beside the web apps. They differ from the double-click
build in four ways only: the fonts are the site's own ../assets/fonts/ files, since its
Content-Security-Policy (font-src 'self') refuses data: fonts; the pages link each other by their site
paths (kb-fm1, frank-fm1); the Sample Found mark links home as the web apps' does (../); and each has the
site's head, with its description, its address and its picture for a shared link.
Each font must be in DIR/../assets/fonts/, and one that differs from page/fonts/ is named, since the
site's is the file a visitor gets. The site needs both pages and both carry the firmware's source link,
so without a firmware that passes nothing is written.

FRANK FOR FM-1 CARRIES THE FIRMWARE, which only the Windows laptop builds: PATH is the page its
`build.bat --package` writes, FM1-Official-Open-Source.html, by default firmware/FM1-Official-Open-Source.html
(gitignored). page/firmware.py reads and checks it and the Frank page embeds the package. Both pages
carry its GPL source link and its license notices, so one source link serves both. Without a firmware
that passes, KB × FM-1 is still built, saying it carries no source link or notices, Frank for
FM-1 is refused and any old copy of it in build/page/ is removed, and the exit status is 1.

A FIRMWARE BUILT FROM OTHER SOURCE IS REFUSED, AND NOTHING IS WRITTEN. The pages describe the firmware
from app/ as it is here (the screen's words, its release), so app/ must be exactly the commit the
firmware's source link names (page/firmware.py stale()). When it isn't, build.py says how to get a
firmware that matches: push this commit, run build.bat --package on the laptop with FM1_SOURCE_URL
naming it, and copy the page into firmware/. A release's source link names the public repo's tag instead
(samplefound/frank-fm1, v and GENERATE_RELEASE), which holds the same app/ under commits of its own. For
that one, the commit the laptop built is given by --built-from, or by a file named BUILT_FROM beside the
firmware page holding its hash. --test-fixture skips that check for page/test's fixtures,
whose source link names no commit, and refuses to write into build/page.

Each source's markers are filled: M-VAVE's three workbench scripts from sdk/ (WebUpdate.js, Samples.js,
I18n.js), the page's own scripts (page/sea5.js, page/core.js, page/library.js, page/transfer.js,
page/grooves.js, page/assemble.js, page/generate.js), the fonts in
page/fonts/ as base64, the PNGs in page/img/ as data: URIs, a build stamp, and the firmware's release, GENERATE_RELEASE from app/screen.c, which
the pages name the firmware by. The two land side by side in build/page/ (gitignored), which
is what their links to each other expect.

M-VAVE'S SCRIPTS GO IN UNCHANGED, AND THAT IS CHECKED, NOT ASSUMED. Each must match the SHA-256 that
sdk/manifest.json pins for it, the same pin sdk/Build.ps1 holds the firmware build to, or nothing is
written. The page's transfers to the FM-1 run on exactly the code M-VAVE's own workbench runs.

The stamp names the commit, and says when page/ has changes that aren't committed, so the footer of a
page on any machine says which build it is.

Standard-library python3 only.
"""
import base64
import datetime
import hashlib
import json
import os
import re
import subprocess
import sys

PAGE = os.path.dirname(os.path.realpath(__file__))
ROOT = os.path.dirname(PAGE)
OUT_DIR = os.path.join(ROOT, "build", "page")
# source: (output name, includes, fonts, stamps, releases) the source must hold exactly, its scripts included
PAGES = {
    "page/assemble.html": ("KB × FM-1.html", 9, 5, 1, 3),
    "page/generate.html": ("Frank × FM-1.html", 4, 5, 1, 2),
}
# samplefound.com's look, page/look/: its colors and bar (site.css, bar.html, scheme.html and picker.html, all
# copied from sample-found) and what they do to these pages (skin.css). /*@look FILE*/ is one of them, with
# @who@ (the crew member's page and color on the site), @name@, @tag@ and @symbol@ (page/look/WHO.svg) filled in.
CREW = {"page/assemble.html": ("kb", "KB", "Making the pieces fit."),
        "page/generate.html": ("frank", "Frank", "A drummer built from parts.")}
LOOKS = 5
# source: the image markers it must hold, so the page stays one file that works offline. /*@image FILE*/ is
# one of page/img/'s PNGs as a data: URI; /*@images DIR*/ is a JS object of every PNG in page/img/DIR, by
# name without .png, each a data: URI. Frank × FM-1's are the FM-1's own screens, as tools/screens
# draws them: GEN on Welcome, KIT on Your kits, and Play's step-through.
IMAGES = {"page/generate.html": 3}
PINNED = ("sdk/WebUpdate.js", "sdk/Samples.js", "sdk/I18n.js")
OURS = ("page/sea5.js", "page/core.js", "page/library.js", "page/transfer.js", "page/grooves.js", "page/assemble.js",
        "page/generate.js")
FIRMWARE_PAGE = "page/generate.html"
FIRMWARE_DEFAULT = os.path.join(ROOT, "firmware", "FM1-Official-Open-Source.html")
sys.path.insert(0, PAGE)
import firmware  # noqa: E402  (page/firmware.py)


def die(msg):
    sys.stderr.write("build.py: %s\nNothing was written.\n" % msg)
    sys.exit(1)


def read(rel):
    with open(os.path.join(ROOT, rel), "rb") as fh:
        return fh.read()


def rebuild(why, fw):
    """A firmware that app/ here doesn't match: what's wrong, and how to get one that does."""
    def git(*args):
        try:
            return subprocess.run(["git", "-C", ROOT] + list(args), capture_output=True, text=True).stdout.strip()
        except OSError:
            return ""
    head, dirty = git("rev-parse", "HEAD"), git("status", "--porcelain", "--untracked-files=all", "--", "app")
    pinned = re.search(r"/archive/[0-9a-f]{7,40}\.zip$", fw["source"])
    commit = "<that commit's full hash>" if dirty or not head else head
    url = fw["source"] if firmware.TAG.match(fw["source"]) else re.sub(r"[0-9a-f]{7,40}\.zip$", lambda m: commit + ".zip", fw["source"]) if pinned else "the https:// address of that commit's source archive"
    step = "commit app/'s changes and push that commit" if dirty else "push this commit (%s)" % (head[:7] or "HEAD")
    return ("%s. The pages describe the firmware from app/ as it is here, so they would describe firmware other than the one "
            "Frank × FM-1 installs. Rebuild the firmware from this source: %s, pull it on the Windows laptop, run "
            "build.bat --package there with FM1_SOURCE_URL set to %s, and copy its build\\official-web\\FM1-Official-Open-Source.html "
            "into this repo as firmware/FM1-Official-Open-Source.html. Then build again." % (why, step, url))


def firmware_release():
    """The release the firmware shows on its FX screen's last line, GENERATE_RELEASE in app/screen.c,
    which the pages name the firmware by. app/ is held to the firmware's own source (stale()), so this
    is the release of the firmware the page carries."""
    m = re.search(r'(?m)^#define GENERATE_RELEASE "([0-9][0-9.]*)"$', read("app/screen.c").decode("utf-8"))
    if not m:
        die("app/screen.c defines no GENERATE_RELEASE, which the pages name the firmware by.")
    return m.group(1)


def color_sets():
    """The screen's color sets, app/palettes.h, as the Install step's picker draws them: a list of CSS
    colors a set, in the firmware's own order, since the page sends a set's place in it."""
    text = read("app/palettes.h").decode("utf-8")
    sets = re.findall(r"\{((?:0x[0-9a-f]{4}(?:, )?)+)\},\s*/\* ([A-Z]+) \*/", text)
    many = re.search(r"PALETTES = (\d+)", text)
    if not sets or not many or len(sets) != int(many.group(1)):
        die("app/palettes.h doesn't read as the color sets tools/genfont/palettes.py writes.")

    def css(v):
        v = int(v, 16)
        r, g, b = v >> 11, v >> 5 & 63, v & 31
        return "#%02x%02x%02x" % (r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2)
    return json.dumps([[name.capitalize()] + [css(v) for v in row.split(", ")] for row, name in sets], separators=(",", ":"))


def stamp():
    day = datetime.date.today().isoformat()
    try:
        head = subprocess.run(["git", "-C", ROOT, "rev-parse", "--short", "HEAD"], capture_output=True, text=True, check=True).stdout.strip()
        changed = subprocess.run(["git", "-C", ROOT, "status", "--porcelain", "--", "page"], capture_output=True, text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return day
    return "%s from %s%s" % (day, head, " with uncommitted changes" if changed else "")


def looks(rel, html):
    """The page with samplefound.com's look on it (page/look/), for its crew member."""
    who, name, tag = CREW[rel]

    def look(m):
        part = read("page/look/" + m.group(1)).decode("utf-8").rstrip("\n")
        for mark, value in (("@symbol@", read("page/look/%s.svg" % who).decode("utf-8").strip()), ("@who@", who), ("@name@", name), ("@tag@", tag)):
            part = part.replace(mark, value)
        return part
    html, n = re.subn(r"/\*@look ([\w.-]+)\*/", look, html)
    if n != LOOKS:
        die("%s has %d look markers; the build expects %d." % (rel, n, LOOKS))
    return html


def with_firmware(html, fw):
    """Frank × FM-1's firmware markers: the package for its script, and the source link in its install step."""
    import html as markup
    html, a = re.subn(r"/\*@firmware\*/", lambda m: firmware.script(fw), html)
    html, b = re.subn(r"/\*@source\*/", lambda m: markup.escape(fw["source"], quote=True), html)
    html, c = re.subn(r"/\*@palettes\*/", lambda m: color_sets(), html)
    if c != 1:
        die("%s has %d color set markers; the build expects 1." % (FIRMWARE_PAGE, c))
    if a != 1 or b < 1:
        die("%s has %d firmware and %d source markers; the build expects 1 and at least 1." % (FIRMWARE_PAGE, a, b))
    return html


def midi_steps(html, sends):
    """Play's steps for recording Frank's notes, kept only when the firmware in the page sends them. The page
    must never offer what its firmware can't do: 1.3's first builds (to dd46312) sent no notes at all."""
    html, n = re.subn(r'(?m)^ *<details [^>]*data-midi>.*</details>\n|<li data-midi>.*?</li>', "" if not sends else lambda m: m.group(0).replace(" data-midi", ""), html)
    at = html.index("const STEPS = ") + len("const STEPS = ")
    steps, size = json.JSONDecoder().raw_decode(html[at:])
    if n != 7 or "his notes" not in steps[-1]["cap"] or any("his notes" in s["cap"] for s in steps[:-1]):
        die("%s has %d lines marked data-midi and %d steps; the build expects 7, and the last step alone to record his notes." % (FIRMWARE_PAGE, n, len(steps)))
    return html if sends else html[:at] + json.dumps(steps[:-1], ensure_ascii=False) + html[at + size:]


def sends_midi(args, fw):
    """Whether the firmware's own source sends Frank's notes. A test fixture's firmware names no commit, so it's asked for."""
    if args.test_fixture:
        return args.midi
    pinned = re.search(r"/archive/([0-9a-f]{7,40})\.zip$", fw["source"])
    commit = pinned.group(1) if pinned else firmware.built_from(os.path.abspath(args.firmware), args.built_from)
    if not commit:
        die("no commit is named for this firmware, so the page can't tell whether it sends Frank's notes.")
    got = subprocess.run(["git", "-C", ROOT, "show", commit + ":app/generate/gen_play.c"], capture_output=True, text=True)
    if got.returncode:
        die("can't read app/generate/gen_play.c at %s, which says whether this firmware sends Frank's notes." % commit)
    return "fm1_midi_send_port" in got.stdout


def licenses(rel, html, fw):
    """Both pages end their footer with the same block: the firmware package's GPL source link and its
    notices (LICENSE.md and THIRD_PARTY.md). Without a firmware, it says this copy carries neither."""
    import html as markup
    if fw:
        url = markup.escape(fw["source"], quote=True)
        block = ('<p>Source code (GPL-3.0): <a href="%s" target="_blank" rel="noopener noreferrer"><code>%s</code></a></p>\n'
                 '    <details><summary>Licenses and notices</summary><pre>%s</pre></details>'
                 % (url, url, markup.escape(fw["notices"]).replace("/*@", "/*&#64;")))
    else:
        block = "<p>Built without the firmware package, so this copy carries no source link or license notices.</p>"
    html, n = re.subn(r"/\*@licenses\*/", lambda m: block, html)
    if n != 1:
        die("%s has %d licenses markers; the build expects 1." % (rel, n))
    return html


# ---- The site build (--site DIR): the fonts, the links home and to each other, and the names.
# source: (its name on the site, its double-click link to the other page, that page's site path)
SITE = {"page/assemble.html": ("kb-fm1.html", "Frank%20%C3%97%20FM-1.html", "frank-fm1"),
        "page/generate.html": ("frank-fm1.html", "KB%20%C3%97%20FM-1.html", "kb-fm1")}
# What a browser tab and a search result add to each page's name on the site. The double-click pages keep the name alone.
TITLE = {"page/assemble.html": "KB × FM-1: drum kit builder", "page/generate.html": "Frank × FM-1: drum machine firmware"}
# What a search result and a shared link say: each page's description, its picture on the site and the picture's words.
ABOUT = {"page/assemble.html": ("Build drum kits for the M-VAVE FM-1 from your own WAV files, hear each one as the FM-1 will play it, and write up to 16 to a unit running Frank.",
                                "kb", "KB, drum kit builder: making the pieces fit."),
         "page/generate.html": ("Turn an M-VAVE FM-1 into a drum machine. Install Frank over USB from Chrome, then learn him one move at a time.",
                                "frank", "Frank, drum groove generator: a drummer built from parts.")}
HOME, SITE_HOME = 'href="https://samplefound.com/', 'href="../'


def site_font(site, name):
    """The site's own copy of a font, as the web apps load it, after checking the site has it."""
    theirs, ours = os.path.join(site, "..", "assets", "fonts", name), os.path.join(PAGE, "fonts", name)
    if not os.path.isfile(theirs):
        die("the site build loads ../assets/fonts/%s, and there is no %s: --site takes a site's apps/ folder, beside its assets/fonts/."
            % (name, os.path.normpath(theirs)))
    with open(theirs, "rb") as a, open(ours, "rb") as b:
        if a.read() != b.read():
            print("NOTE: the site's %s differs from page/fonts/%s; the site's is the one its pages load." % (name, name))
    return "../assets/fonts/" + name


def site_head(rel, html):
    """The tags every page on the site has after its title, which a page opened from disk has no use for."""
    title = re.findall(r"<title>([^<]+)</title>\n", html)
    if len(title) != 1 or "canonical" in html:
        die("%s has %d titles, or a canonical link already." % (rel, len(title)))
    about, who, alt = ABOUT[rel]
    url = "https://samplefound.com/"
    at = url + "apps/" + SITE[rel][0][:-len(".html")]
    og = [("type", "website"), ("site_name", "Sample Found"), ("title", TITLE[rel]), ("description", about), ("url", at),
          ("image", url + "assets/share/%s.png" % who), ("image:type", "image/png"), ("image:width", "1200"), ("image:height", "630"), ("image:alt", alt)]
    tags = ['<meta name="description" content="%s">' % about, '<link rel="canonical" href="%s">' % at]
    tags += ['<meta property="og:%s" content="%s">' % t for t in og]
    tags += ['<meta name="twitter:card" content="summary_large_image">', '<link rel="icon" href="../favicon.ico" sizes="16x16 32x32 48x48">',
             '<link rel="apple-touch-icon" href="../assets/marks/sample-found/sf-icon-180.png">']
    return html.replace("<title>%s</title>\n" % title[0], "<title>%s</title>\n" % TITLE[rel] + "\n".join(tags) + "\n", 1)


def for_site(rel, html):
    """The site's copy links home and to its crew member's page as the web apps do, the other page by its site path, and has the site's head."""
    _, link, path = SITE[rel]
    if html.count(HOME) != 3 or link not in html:
        die("%s has %d links to the site and %d to %s; the site build expects 3 and at least 1." % (rel, html.count(HOME), html.count(link), link))
    html = html.replace(HOME, SITE_HOME).replace(link, path)
    if "%20FM-1.html" in html:
        die("%s links a double-click page name the site build doesn't map." % rel)
    return site_head(rel, html)


def main():
    import argparse
    ap = argparse.ArgumentParser(description="Build the FM-1 pages into build/page/, or the site's copies with --site.")
    ap.add_argument("--firmware", default=FIRMWARE_DEFAULT, help="the laptop's FM1-Official-Open-Source.html (default: %(default)s)")
    where = ap.add_mutually_exclusive_group()
    where.add_argument("--out", default=OUT_DIR, help="where the pages go (default: %(default)s); page/test builds its fixture pages elsewhere")
    where.add_argument("--site", metavar="DIR", help="build the samplefound.com pages, kb-fm1.html and frank-fm1.html, into DIR, a site's apps/ folder")
    ap.add_argument("--built-from", metavar="COMMIT", help="the commit here the laptop built, for a firmware whose source link names a release tag "
                    "(default: the BUILT_FROM file beside the firmware)")
    ap.add_argument("--test-fixture", action="store_true",
                    help="page/test only: build from a test fixture, whose source link names no commit here, without holding app/ to it")
    ap.add_argument("--midi", action="store_true", help="with --test-fixture: as for a firmware that sends Frank's notes over MIDI")
    args = ap.parse_args()
    site = os.path.abspath(args.site) if args.site else None
    out_dir = site or os.path.abspath(args.out)
    if args.test_fixture and out_dir == OUT_DIR:
        die("--test-fixture builds test pages, and build/page is where the real ones go; page/test builds elsewhere.")
    try:
        fw, refused = firmware.read(os.path.abspath(args.firmware), ROOT), None
    except firmware.Refused as e:
        fw, refused = None, str(e)
    if site and refused:
        die("the site build needs both pages, and both carry the firmware's source link, so it needs a firmware that passes: %s" % refused)
    # Both pages describe the firmware from app/ as it is here, so app/ must be what it was built from.
    if fw and not args.test_fixture:
        why = firmware.stale(fw, ROOT, firmware_release(), firmware.built_from(os.path.abspath(args.firmware), args.built_from))
        if why:
            die(rebuild(why, fw))
    manifest = json.loads(read("sdk/manifest.json"))["files"]
    scripts = {}
    for rel in PINNED:
        data = read(rel)
        got, want = hashlib.sha256(data).hexdigest(), manifest.get(rel)
        if got != want:
            die("%s is not the file sdk/manifest.json pins (sha256 %s, pinned %s)." % (rel, got[:16], (want or "none")[:16]))
        scripts[rel] = data.decode("utf-8")
    for rel in OURS:
        scripts[rel] = read(rel).decode("utf-8")
    for rel, text in scripts.items():
        # Inside <script>, either of these would end the script or change how the HTML parser reads it.
        if re.search(r"</script|<!--", text, re.I):
            die("%s contains </script or <!--, which can't sit inside a <script> element." % rel)
    own = "".join(looks(rel, read(rel).decode("utf-8")) for rel in PAGES) + "".join(scripts[rel] for rel in OURS)
    for bad, name in ((chr(0x2014), "an em dash"), (chr(0x2013), "an en dash"), (chr(0x2018), "a curly quote"), (chr(0x2019), "a curly quote"),
                      (chr(0x201C), "a curly quote"), (chr(0x201D), "a curly quote")):
        if bad in own:
            die("the pages' own text has %s; the house writing rules forbid it." % name)
    # The pages are public, and a person is named there only as Worn PK. The notices are left alone:
    # third parties' copyright lines name their own people.
    if re.search(r"\bPat" r"rick\b", own):
        die("the pages' own text names someone; a public page names Worn PK, or no one.")

    def include(m):
        rel = m.group(1)
        if rel not in scripts:
            die("a page includes %s, which is not one of the files this build carries." % rel)
        return scripts[rel]

    def font(m):
        path = os.path.join(PAGE, "fonts", m.group(1))
        if not os.path.isfile(path):
            die("no font at %s" % path)
        if site:
            return site_font(site, m.group(1))
        with open(path, "rb") as fh:
            return "data:font/woff2;base64," + base64.b64encode(fh.read()).decode("ascii")

    def png(path):
        if not os.path.isfile(path):
            die("no image at %s" % path)
        with open(path, "rb") as fh:
            data = fh.read()
        if data[:8] != b"\x89PNG\r\n\x1a\n":
            die("%s isn't a PNG" % path)
        return "data:image/png;base64," + base64.b64encode(data).decode("ascii")

    def image(m):
        return png(os.path.join(PAGE, "img", m.group(1)))

    def images(m):
        folder = os.path.join(PAGE, "img", m.group(1))
        names = sorted(n for n in os.listdir(folder) if n.endswith(".png")) if os.path.isdir(folder) else []
        if not names:
            die("no images in %s" % folder)
        return json.dumps({n[:-4]: png(os.path.join(folder, n)) for n in names}, separators=(",", ":"))

    built, when, release = [], stamp(), firmware_release()
    for rel, (name, n_inc, n_font, n_stamp, n_release) in PAGES.items():
        html = looks(rel, read(rel).decode("utf-8"))
        html, i = re.subn(r"/\*@include ([\w./-]+)\*/", include, html)
        html, f = re.subn(r"/\*@font ([\w.-]+)\*/", font, html)
        html, t = re.subn(r"/\*@stamp\*/", when, html)
        html, v = re.subn(r"/\*@release\*/", release, html)
        if (i, f, t, v) != (n_inc, n_font, n_stamp, n_release):
            die("%s has %d includes, %d fonts, %d stamps and %d releases; the build expects %d, %d, %d and %d."
                % (rel, i, f, t, v, n_inc, n_font, n_stamp, n_release))
        html, g = re.subn(r"/\*@image ([\w./-]+)\*/", image, html)
        html, gs = re.subn(r"/\*@images ([\w-]+)\*/", images, html)
        if g + gs != IMAGES.get(rel, 0):
            die("%s has %d image markers; the build expects %d." % (rel, g + gs, IMAGES.get(rel, 0)))
        if rel == FIRMWARE_PAGE:
            if not fw:
                continue
            html = midi_steps(with_firmware(html, fw), sends_midi(args, fw))
        html = licenses(rel, html, fw)
        if site:
            name, html = SITE[rel][0], for_site(rel, html)
        if "/*@" in html:
            die("%s leaves a marker unfilled: %s" % (rel, html[html.index("/*@"):html.index("/*@") + 40]))
        built.append((name, html))
    os.makedirs(out_dir, exist_ok=True)
    for name, html in built:
        out = os.path.join(out_dir, name)
        with open(out + ".partial", "w", encoding="utf-8") as fh:
            fh.write(html)
        os.replace(out + ".partial", out)
        print("%s  %d bytes" % (out, len(html.encode("utf-8"))))
    print(when)
    if refused:
        # An old Frank page would carry an older or unchecked firmware, so it goes, as M-VAVE's own
        # build clears its page before a check can stop it (tools/Build-Web.ps1).
        old = os.path.join(out_dir, PAGES[FIRMWARE_PAGE][0])
        if os.path.exists(old):
            os.remove(old)
        sys.stdout.flush()
        sys.stderr.write("build.py: Frank × FM-1 was not built: %s\n" % refused)
        sys.exit(1)
    f = fw["facts"]
    print("firmware %s %s, build %s, package %s (%d bytes), source %s" % (f["product"], f["release"], f["build"][:16], f["sha256"][:16], f["bytes"], f["source"]))
    if args.test_fixture:
        print("test fixture: app/ wasn't held to the firmware's source commit.")


if __name__ == "__main__":
    main()
