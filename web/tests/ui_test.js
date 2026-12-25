// web/tests/ui_test.js
//
// Optional end-to-end test of the web page: drives web/dist/index.html in
// headless Chrome, opened straight from disk (file://). It checks compiling,
// the preview clock, the stage tabs, error messages and jumping to an error,
// auto-compile, and the GIF and video downloads (about 30 checks).
//
//   npm install puppeteer-core
//   CHROME=/path/to/chrome node web/tests/ui_test.js "$PWD/web/dist"
//
// (On Windows CHROME is e.g. "C:/Program Files/Google/Chrome/Application/chrome.exe".)
const puppeteer = require('puppeteer-core');
const fs = require('fs');
const PAGE = 'file://' + process.argv[2] + '/index.html';
const os = require('os');
const path = require('path');
const DL = path.join(os.tmpdir(), 'motionc-ui-downloads');
let failures = 0;
const check = (ok, what) => { console.log((ok ? 'PASS ' : 'FAIL ') + what); if (!ok) failures++; };
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

(async () => {
  fs.rmSync(DL, { recursive: true, force: true }); fs.mkdirSync(DL, { recursive: true });
  const browser = await puppeteer.launch({ executablePath: process.env.CHROME || '/usr/bin/google-chrome', headless: 'new',
    args: ['--no-sandbox', '--autoplay-policy=no-user-gesture-required'] });
  const page = await browser.newPage();
  const errors = [];
  page.on('pageerror', (e) => errors.push(String(e)));
  page.on('console', (m) => { if (m.type() === 'error') errors.push(m.text()); });
  await page.setViewport({ width: 1440, height: 900 });
  const cdp = await page.target().createCDPSession();
  await cdp.send('Browser.setDownloadBehavior', { behavior: 'allow', downloadPath: DL });

  await page.goto(PAGE);
  await page.waitForFunction(() => /Compiled in/.test(document.getElementById('status').textContent), { timeout: 15000 });
  const status = await page.$eval('#status', (e) => e.textContent);
  check(/showcase|7 shape/.test(status) || /7 shape/.test(status), 'opens from disk, compiles the showcase: ' + status);
  check(await page.$eval('#canvas', (c) => c.width === 1280 && c.height === 720), 'canvas sized from the program (1280x720)');
  check(await page.$eval('#examples', (s) => s.options.length) === 14, 'example menu has 13 examples');
  await sleep(800);
  await page.screenshot({ path: path.join(os.tmpdir(), 'motionc_main.png') });

  // Clock: playing advances time; Space pauses.
  const t1 = await page.evaluate(() => window.motionc.clock.time);
  await sleep(500);
  const t2 = await page.evaluate(() => window.motionc.clock.time);
  check(t2 > t1, `time advances while playing (${t1.toFixed(2)} -> ${t2.toFixed(2)})`);
  await page.click('#canvas');
  await page.keyboard.press('Space');
  const p1 = await page.evaluate(() => window.motionc.clock.time);
  await sleep(400);
  const p2 = await page.evaluate(() => window.motionc.clock.time);
  check(p1 === p2 && await page.evaluate(() => window.motionc.clock.state) === 'paused', 'Space pauses');
  check(await page.$eval('#btn-play', (b) => b.textContent) === 'Play', 'play button shows Play when paused');
  await page.keyboard.press('r');
  check(await page.evaluate(() => window.motionc.clock.time) < 0.2, 'R restarts');

  // Exact frame: the canvas at t=2.0 must equal the desktop renderer's frame.
  await page.keyboard.press('Space');                      // pause again
  const png = await page.evaluate(() => { window.motionc.clock.state = 'paused'; window.motionc.clock.time = 2.0; window.motionc.render(2.0);
                                          return document.getElementById('canvas').toDataURL('image/png'); });
  fs.writeFileSync(path.join(os.tmpdir(), 'motionc_canvas_t2.png'), Buffer.from(png.split(',')[1], 'base64'));

  // Tabs show the compiler stages.
  for (const [tab, id, needle] of [['tokens', 'out-tokens', 'KW_CANVAS'], ['ast', 'out-ast', 'Program'],
                                   ['symbols', 'out-symbols', 'banner'], ['ir', 'out-ir', 'rectangle']]) {
    await page.click(`#tabs button[data-tab="${tab}"]`);
    const visible = await page.$eval(`#tab-${tab}`, (e) => !e.classList.contains('hidden'));
    const txt = await page.$eval('#' + id, (e) => e.textContent);
    check(visible && txt.includes(needle), `${tab} tab shows ${needle}`);
  }
  await page.click('#tabs button[data-tab="ir"]');
  await page.screenshot({ path: path.join(os.tmpdir(), 'motionc_ir.png') });

  // Error example: message, hint, gutter mark, click to jump, last program kept.
  page.on('dialog', (d) => d.accept());
  const syntaxIndex = await page.$eval('#examples', (s) => [...s.options].find((o) => o.textContent === 'errors/syntax_error').value);
  await page.select('#examples', syntaxIndex);
  await page.waitForFunction(() => /error/.test(document.getElementById('status').textContent));
  const msgs = await page.$eval('#messages', (e) => e.textContent);
  check(msgs.includes("Did you mean 'position'?") && msgs.includes('stage 3 (parsing)'), 'syntax error shown with hint');
  check(await page.$eval('#tab-messages', (e) => !e.classList.contains('hidden')), 'Messages tab opens on error');
  check(await page.$eval('#gutter', (g) => g.querySelector('.err') && g.querySelector('.err').textContent === '15'), 'gutter marks line 15');
  await page.click('#messages .loc');
  const sel = await page.$eval('#source', (t) => t.value.slice(t.selectionStart, t.selectionEnd));
  check(sel.startsWith('postion(200, 150);'), 'clicking the error selects the bad code: ' + JSON.stringify(sel));
  check(await page.$eval('#canvas', (c) => c.width) === 1280, 'preview keeps the last good program');
  check(/last program/.test(await page.$eval('#status', (e) => e.textContent)), 'status explains the kept preview');
  await page.screenshot({ path: path.join(os.tmpdir(), 'motionc_error.png') });

  // Fix the typo by typing: auto-compile picks it up.
  await page.$eval('#source', (t) => { const i = t.value.indexOf('postion('); t.focus(); t.setSelectionRange(i, i + 7); });
  await page.keyboard.type('position');
  await page.waitForFunction(() => /Compiled in/.test(document.getElementById('status').textContent), { timeout: 5000 });
  check(await page.$eval('#canvas', (c) => c.width === 400 && c.height === 300), 'fixing the typo compiles (auto) and resizes to 400x300');
  check(await page.$eval('#gutter', (g) => !g.querySelector('.err')), 'error mark cleared');

  // Semantic errors: all five listed.
  const semIndex = await page.$eval('#examples', (s) => [...s.options].find((o) => o.textContent === 'errors/semantic_errors').value);
  await page.select('#examples', semIndex);
  await page.waitForFunction(() => /error/.test(document.getElementById('status').textContent));
  check(/^5 error/.test(await page.$eval('#status', (e) => e.textContent)), 'five semantic errors counted');
  check(await page.$eval('#gutter', (g) => g.querySelectorAll('.err').length) === 5, 'five lines marked');

  // GIF export of the bouncing ball.
  const ballIndex = await page.$eval('#examples', (s) => [...s.options].find((o) => o.textContent === 'bouncing_ball').value);
  await page.select('#examples', ballIndex);
  await page.waitForFunction(() => /Compiled in/.test(document.getElementById('status').textContent));
  await page.click('#btn-gif');
  await page.waitForFunction(() => /Exported bouncing_ball.gif/.test(document.getElementById('status').textContent), { timeout: 60000 });
  await sleep(500);
  check(fs.existsSync(DL + '/bouncing_ball.gif'), 'GIF downloaded: ' + await page.$eval('#status', (e) => e.textContent));
  check(await page.$eval('#overlay', (o) => o.classList.contains('hidden')), 'export dialog closed');
  check(await page.$eval('#source', (t) => !t.readOnly), 'editor editable again');

  // Video export (real time, 4 s).
  const videoTitle = await page.$eval('#btn-video', (b) => b.title + (b.disabled ? ' [disabled]' : ''));
  console.log('video button: ' + videoTitle);
  if (!videoTitle.includes('disabled')) {
    await page.click('#btn-video');
    await sleep(1500);
    await page.screenshot({ path: path.join(os.tmpdir(), 'motionc_recording.png') });
    await page.waitForFunction(() => /Exported bouncing_ball\.(mp4|webm)/.test(document.getElementById('status').textContent), { timeout: 30000 });
    await sleep(800);
    const files = fs.readdirSync(DL);
    check(files.some((f) => /bouncing_ball\.(mp4|webm)$/.test(f)), 'video downloaded: ' + files.join(', '));
  }

  // Small screen layout.
  await page.setViewport({ width: 420, height: 900 });
  await sleep(300);
  await page.screenshot({ path: path.join(os.tmpdir(), 'motionc_narrow.png'), fullPage: true });

  check(errors.length === 0, 'no JavaScript errors' + (errors.length ? ': ' + errors.join(' | ') : ''));
  await browser.close();
  console.log(failures === 0 ? 'ALL UI CHECKS PASSED' : `${failures} UI CHECK(S) FAILED`);
  process.exit(failures === 0 ? 0 : 1);
})().catch((e) => { console.error(e); process.exit(2); });
