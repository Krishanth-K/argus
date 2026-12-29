"""Generate docs/architecture.svg (and optionally an HTML page with a parts list).

Usage: python3 tools/gen_architecture.py docs/architecture.svg [page.html]
Edit the box()/line()/lbl() calls below to change the diagram.
"""
import pathlib, sys
out_svg = sys.argv[1]
out_html = sys.argv[2] if len(sys.argv) > 2 else None
E = []
def box(x, y, w, h, cls, lines):
    E.append(f'<rect class="{cls}" x="{x}" y="{y}" width="{w}" height="{h}" rx="6"/>')
    cx = x + w / 2
    n = len(lines)
    y0 = y + h / 2 - (n - 1) * 8 + 4
    for i, s in enumerate(lines):
        c = "t" if i == 0 else "s"
        E.append(f'<text class="{c}" x="{cx:g}" y="{y0 + i*17:g}" text-anchor="middle">{s}</text>')
def line(pts, both=False):
    d = " ".join(f"{x},{y}" for x, y in pts)
    st = ' marker-start="url(#a)"' if both else ""
    E.append(f'<polyline class="ln" points="{d}" marker-end="url(#a)"{st}/>')
def lbl(x, y, s, anchor="middle"):
    E.append(f'<text class="l" x="{x}" y="{y}" text-anchor="{anchor}">{s}</text>')

# column A: who asks
box(20, 60, 200, 56, "ext", ["Apps that ask", "sudo, polkit, lock screen, login"])
line([(120,116),(120,160)]); lbl(128,142,"authenticate","start")
box(20, 160, 200, 56, "ext", ["Linux-PAM", "/etc/pam.d/* · auth sufficient"])
line([(120,216),(120,270)]); lbl(128,247,"pam_sm_authenticate","start")
box(20, 270, 200, 80, "mine", ["pam_faceid.so", "pam/ · C11", "I write this"])
line([(120,350),(120,400)]); lbl(128,379,"anything but match","start")
box(20, 400, 200, 56, "ext", ["Password prompt", "normal fallback"])
box(20, 500, 200, 70, "ai", ["faceid CLI", "src/cli", "enroll · test · list"])

# socket
box(300, 170, 100, 430, "ext", ["Unix socket", "/run/faceid/", "faceid.sock", "FACEID/1", "text lines"])
line([(220,296),(300,296)]); lbl(260,290,"AUTH")
line([(300,326),(220,326)]); lbl(260,320,"result")
line([(220,535),(300,535)]); lbl(260,529,"ENROLL…")

# daemon container
E.append('<rect class="daemon" x="440" y="40" width="820" height="600" rx="10"/>')
E.append('<text class="h" x="460" y="66">faceidd · root daemon</text>')
E.append('<text class="s" x="460" y="84">src/faceidd · started by systemd on first connect · C++20</text>')

box(460, 170, 140, 270, "review", ["Request handler", "peer check", "policy", "rate limit"])
line([(400,220),(460,220)]); lbl(430,214,"request")
line([(460,400),(400,400)]); lbl(430,394,"reply")

box(640, 170, 130, 64, "review", ["Camera", "V4L2 · emitter"])
box(800, 170, 130, 64, "review", ["Detect", "YuNet"])
box(960, 170, 130, 64, "review", ["Align + embed", "SFace"])
box(1120, 170, 120, 64, "review", ["Match", "cosine"])
line([(600,202),(640,202)]); lbl(620,196,"open")
line([(770,202),(800,202)]); lbl(785,162,"Frame")
line([(930,202),(960,202)]); lbl(945,162,"box + 5 points")
line([(1090,202),(1120,202)]); lbl(1105,162,"embedding")

box(1120, 80, 120, 60, "review", ["Template store", "libsodium · TPM"])
line([(1180,140),(1180,170)]); lbl(1188,160,"templates","start")

box(800, 290, 290, 64, "review", ["Liveness", "IR presence · lit vs unlit · RGB vs IR"])
box(1120, 290, 120, 64, "mine", ["Decision", "I write this"])
line([(740,234),(740,322),(800,322)]); lbl(748,268,"IR frames","start")
line([(1180,234),(1180,290)]); lbl(1188,266,"score","start")
line([(1090,322),(1120,322)]); lbl(1105,284,"signals")
line([(1180,354),(1180,480),(560,480),(560,440)]); lbl(870,472,"match / no_match / spoof / timeout")

# outside the daemon
box(440, 700, 150, 60, "ext", ["journald", "decisions + timing"])
box(610, 700, 150, 60, "ext", ["Camera hardware", "video0 RGB · video2 IR"])
box(780, 700, 150, 60, "ext", ["models/*.onnx", "YuNet · SFace"])
box(950, 700, 150, 60, "ext", ["config.toml", "/etc/faceid"])
box(1120, 700, 140, 60, "ext", ["/var/lib/faceid", "templates + TPM key"])
line([(490,440),(490,700)]); lbl(498,600,"logs","start")
line([(670,700),(670,234)], both=True); lbl(678,600,"frames · emitter","start")
line([(855,700),(855,640)]); lbl(863,675,"load","start")
line([(1025,700),(1025,640)]); lbl(1033,675,"read","start")
line([(1190,700),(1190,640)]); lbl(1198,675,"read","start")

# legend
E.append('<text class="t" x="20" y="624">Who writes it</text>')
for i, (cls, s) in enumerate([("mine","I write this"),("review","AI drafts, I review"),("ai","AI writes, I skim"),("ext","System / outside")]):
    y = 638 + i*28
    E.append(f'<rect class="{cls}" x="20" y="{y}" width="24" height="16" rx="3"/>')
    E.append(f'<text class="s" x="54" y="{y+12}">{s}</text>')

defs = '<defs><marker id="a" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto-start-reverse"><path class="ah" d="M0,0 L10,5 L0,10 z"/></marker></defs>'
claim = "faceid architecture: sudo and other apps ask Linux-PAM, which calls my pam_faceid.so; it asks the faceidd daemon over a Unix socket; the daemon runs camera, detect, embed, match and liveness, and my decision code returns the result."
body = defs + "".join(E)

light = dict(bg="#e7e4df", ink="#1a1a1a", mf="#f3d3cb", ms="#c8371e", rf="#ffffff", af="#d4d0c9", as_="#8a857d")
css_svg = f"""text{{font-family:'Schibsted Grotesk',system-ui,sans-serif;fill:{light['ink']}}}
.t{{font-size:13px;font-weight:700}}.s{{font-size:11px}}.l{{font-size:11px;font-style:italic}}.h{{font-size:16px;font-weight:700}}
.mine{{fill:{light['mf']};stroke:{light['ms']};stroke-width:2}}.review{{fill:{light['rf']};stroke:{light['ink']};stroke-width:1.3}}
.ai{{fill:{light['af']};stroke:{light['as_']};stroke-width:1.3}}.ext{{fill:none;stroke:{light['ink']};stroke-width:1.2;stroke-dasharray:5 4}}
.daemon{{fill:none;stroke:{light['ink']};stroke-width:1.6}}.ln{{fill:none;stroke:{light['ink']};stroke-width:1.3}}.ah{{fill:{light['ink']}}}"""
svg = (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1280 800" role="img" aria-label="{claim}">'
       f'<style>{css_svg}</style><rect width="1280" height="800" fill="{light["bg"]}"/>{body}</svg>\n')
pathlib.Path(out_svg).write_text(svg)

parts = [
 ("mine","pam_faceid.so","pam/","The PAM plugin. Gets the user, skips remote sessions, sends one AUTH line, maps the reply to a PAM code."),
 ("mine","Decision","src/libfaceid/decision/","Pure logic. K of N matching frames, thresholds, and spoof signals always win."),
 ("review","Request handler","src/faceidd","Checks who is calling (SO_PEERCRED), applies policy for each service, rate-limits, replies."),
 ("review","Camera","libfaceid camera","Opens RGB and IR through V4L2, turns the emitter on and off, hands out Frames."),
 ("review","Detect","libfaceid pipeline","YuNet finds the face box and 5 landmarks."),
 ("review","Align + embed","libfaceid pipeline","SFace crops the face upright and turns it into a vector."),
 ("review","Match","libfaceid embedding","Cosine similarity against the enrolled templates."),
 ("review","Liveness","libfaceid liveness","IR presence, lit vs unlit frames, face in RGB but not in IR: is this a real face?"),
 ("review","Template store","libfaceid store","Encrypted templates in /var/lib/faceid, key sealed in the TPM."),
 ("ai","faceid CLI","src/cli","Enroll, test, list, remove, doctor."),
 ("ext","Unix socket","/run/faceid/faceid.sock","The only link between PAM and the daemon. FACEID/1 text lines."),
]
rows = "".join(f'<li class="{c}"><b>{n}</b><code>{p}</code><span>{d}</span></li>' for c,n,p,d in parts)
html = f"""<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>faceid architecture</title>
<meta name="claude:search" content="Block diagram of a Linux face-unlock system: apps, Linux-PAM, a PAM module, a Unix socket and a root daemon with camera, detection, embedding, matching, liveness and decision blocks. Blocks are colour-coded by who writes them. A list below explains each part.">
<link rel="preconnect" href="https://fonts.googleapis.com"><link rel="preconnect" href="https://fonts.gstatic.com" crossorigin>
<link href="https://fonts.googleapis.com/css2?family=Schibsted+Grotesk:wght@400;700&display=swap" rel="stylesheet">
<style>
:root{{color-scheme:light dark;--bg:light-dark(#e7e4df,#171513);--ink:light-dark(#1a1a1a,#ece9e4);--mf:light-dark(#f3d3cb,#4a1c14);--ms:light-dark(#c8371e,#ff6a4d);--rf:light-dark(#fff,#24221f);--af:light-dark(#d4d0c9,#3a3632);--as:light-dark(#8a857d,#7d776f)}}
:root[data-theme=light]{{color-scheme:light}}:root[data-theme=dark]{{color-scheme:dark}}
*{{box-sizing:border-box;min-width:0}}
body{{margin:0;background:var(--bg);color:var(--ink);font:16px/1.55 'Schibsted Grotesk',system-ui,sans-serif;overflow-x:clip}}
main{{max-width:1320px;margin:0 auto;padding:28px 16px 48px}}
h1{{font-size:clamp(32px,5vw,48px);line-height:1.05;margin:0 0 6px}}
p.lead{{margin:0 0 20px;max-width:70ch}}
figure{{margin:0;background:var(--rf);border-radius:10px;padding:12px}}
.wrap{{overflow-x:auto}}svg{{display:block;width:100%;min-width:900px;height:auto}}
figcaption{{font-size:14px;padding:10px 4px 2px;max-width:90ch}}
svg text{{fill:var(--ink)}}.t{{font-size:13px;font-weight:700}}.s{{font-size:11px}}.l{{font-size:11px;font-style:italic}}.h{{font-size:16px;font-weight:700}}
.mine{{fill:var(--mf);stroke:var(--ms);stroke-width:2}}.review{{fill:var(--rf);stroke:var(--ink);stroke-width:1.3}}
.ai{{fill:var(--af);stroke:var(--as);stroke-width:1.3}}.ext{{fill:none;stroke:var(--ink);stroke-width:1.2;stroke-dasharray:5 4}}
.daemon{{fill:none;stroke:var(--ink);stroke-width:1.6}}.ln{{fill:none;stroke:var(--ink);stroke-width:1.3}}.ah{{fill:var(--ink)}}
h2{{font-size:24px;margin:32px 0 12px}}
ul{{list-style:none;margin:0;padding:0;display:grid;grid-template-columns:repeat(auto-fill,minmax(min(100%,360px),1fr));gap:10px}}
li{{padding:12px 14px;border-radius:8px;display:grid;gap:2px}}
li.mine{{background:var(--mf);border:2px solid var(--ms)}}li.review{{background:var(--rf);border:1.3px solid var(--ink)}}
li.ai{{background:var(--af);border:1.3px solid var(--as)}}li.ext{{border:1.2px dashed var(--ink)}}
code{{font-size:13px;opacity:.8;overflow-wrap:anywhere}}li span{{font-size:15px}}
</style></head><body><main>
<h1>faceid architecture</h1>
<p class="lead">How one unlock flows from sudo through PAM, the socket and the daemon and back. The fill shows who writes each block: red is mine, white is AI-drafted and reviewed by me, grey is AI boilerplate, dashed is the system.</p>
<figure><div class="wrap"><svg viewBox="0 0 1280 800" role="img" aria-label="{claim}">{body}</svg></div>
<figcaption>The PAM module never touches the camera or models. It only sends one line over the socket and waits for the result. Anything other than a match falls through to the normal password prompt.</figcaption></figure>
<h2>Every part, in one line</h2>
<ul>{rows}</ul>
</main></body></html>
"""
if out_html:
    pathlib.Path(out_html).write_text(html)
print("ok")
