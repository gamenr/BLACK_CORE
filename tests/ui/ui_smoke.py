"""UI smoke test (needs: pip install playwright && playwright install chromium).
Run from the project root:  python tests/ui/ui_smoke.py
 A) page opened WITHOUT an engine  -> must fail honestly (no simulated data)
 B) page opened with the test-only bridge -> pages render, no JS errors, Thai/English both work
Proves UI wiring only. It does not test Windows behaviour."""
import asyncio, http.server, threading, functools, pathlib, sys
from playwright.async_api import async_playwright
ROOT = pathlib.Path(__file__).resolve().parents[2]
def serve():
    h = functools.partial(http.server.SimpleHTTPRequestHandler, directory=str(ROOT / "web"))
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), h); threading.Thread(target=srv.serve_forever, daemon=True).start(); return srv
async def main():
    srv = serve(); base = f"http://127.0.0.1:{srv.server_address[1]}/index.html"; fails = []
    def check(c, m):
        if not c: fails.append(m); print("FAIL:", m)
    async with async_playwright() as p:
        b = await p.chromium.launch()
        # ---- A: no engine
        pg = await b.new_page(viewport={"width": 1425, "height": 890}); errs = []
        pg.on("pageerror", lambda e: errs.append(str(e)))
        await pg.goto(base); await pg.wait_for_timeout(600); await pg.click("#boot"); await pg.wait_for_timeout(2500)
        tag = await pg.inner_text("#previewTag") if await pg.locator("#previewTag").is_visible() else ""
        check("NO ENGINE" in tag, f"no-engine tag missing (got {tag!r})")
        body = await pg.inner_text("body")
        for fake in ("Preview GPU", "Preview CPU", "simulated"): check(fake not in body, f"simulated text leaked: {fake}")
        n_toasts = await pg.locator("#toasts .toast").count(); check(n_toasts <= 4, f"toast spam without engine: {n_toasts}")
        check(not errs, f"JS errors without engine: {errs}")
        await pg.close()
        # ---- B: test-only bridge
        pg = await b.new_page(viewport={"width": 1425, "height": 890}); errs = []
        pg.on("pageerror", lambda e: errs.append(str(e)))
        await pg.add_init_script(path=str(ROOT / "tests/ui/mock-bridge.js"))
        await pg.goto(base + "?admin"); await pg.wait_for_timeout(600); await pg.click("#boot"); await pg.wait_for_timeout(700)
        for page in ("performance", "registry", "policy", "network", "backup", "diagnostics", "settings"):
            await pg.click(f"[data-page={page}]"); await pg.wait_for_timeout(700)
            check(await pg.locator(f"#page-{page}").is_visible(), f"page {page} not visible")
        await pg.click("[data-page=diagnostics]"); await pg.wait_for_timeout(700)
        check(await pg.locator("#diagCpu > div").count() >= 5, "diagnostics CPU rows missing")
        for lang_check in range(2):
            await pg.click("#langBtn"); await pg.wait_for_timeout(500)
            await pg.click("[data-page=performance]"); await pg.wait_for_timeout(500)
            txt = await pg.inner_text("#page-performance"); check("tw." not in txt, "untranslated tw.* key visible")
        check(not errs, f"JS errors with bridge: {errs}")
        await b.close()
    srv.shutdown(); print("UI smoke:", "FAILED" if fails else "passed"); sys.exit(1 if fails else 0)
asyncio.run(main())
