/*
 * web/app.js - the MotionC online editor.
 *
 * All the real work happens in C, compiled to WebAssembly (motionc.js):
 *   _mc_compile(source)  the whole compiler (lexer ... IR)
 *   _mc_render(t)        runtime + renderer -> RGBA pixels at time t
 *   _mc_gif_*            GIF export
 * This file only handles the page: the editor, the clock, the canvas,
 * the tabs and the downloads.
 */
'use strict';

(function () {
    const $ = (id) => document.getElementById(id);

    // Kinds for _mc_text() (same order as web/motionc_web.h).
    const TEXT = { REPORT: 0, ERRORS: 1, TOKENS: 2, AST: 3, SYMBOLS: 4, IR: 5 };
    const LINE_HEIGHT = 20;            // px, must match .gutter / #source in style.css
    const STORAGE_KEY = 'motionc.source';

    const editor  = $('source');
    const gutter  = $('gutter');
    const canvas  = $('canvas');
    const ctx     = canvas.getContext('2d');

    let M = null;                      // the WebAssembly module
    let program = null;                // { width, height, fps, duration } of the last good compile
    let exporting = false;
    let cancelRequested = false;
    let compileTimer = 0;
    let saveTimer = 0;
    let errorLines = new Set();
    let exampleName = 'animation';
    let editedSinceLoad = false;

    // ---- composition clock: the same rules as src/runtime/playback.c ------

    const clock = { time: 0, state: 'playing', loop: false };

    function advance(dt) {
        if (clock.state !== 'playing' || !(dt > 0) || !program) return;
        clock.time += dt;
        if (clock.time < program.duration) return;
        if (clock.loop && program.duration > 0) {
            clock.time = clock.time % program.duration;
        } else {
            clock.time = program.duration;
            clock.state = 'finished';      // hold the last frame
        }
    }
    function restart() { clock.time = 0; clock.state = 'playing'; }
    function togglePause() {
        if (clock.state === 'playing') clock.state = 'paused';
        else if (clock.state === 'paused') clock.state = 'playing';
        else restart();                    // finished: play again
    }

    // ---- calling the C code ---------------------------------------------

    // Copy a JavaScript string into WebAssembly memory as UTF-8 (the caller frees it).
    function toC(text) {
        const size = M.lengthBytesUTF8(text) + 1;
        const ptr = M._malloc(size);
        M.stringToUTF8(text, ptr, size);
        return ptr;
    }
    const text = (kind) => M.UTF8ToString(M._mc_text(kind));
    const heap = () => M.HEAPU8;

    function render(time) {
        if (!program) return;
        const ptr = M._mc_render(time);
        if (!ptr) return;
        const bytes = program.width * program.height * 4;
        const pixels = new Uint8ClampedArray(heap().buffer, ptr, bytes);
        ctx.putImageData(new ImageData(pixels, program.width, program.height), 0, 0);
    }

    // ---- compiling --------------------------------------------------------

    function compile() {
        if (!M || exporting) return;
        const src = toC(editor.value);
        const started = performance.now();
        const ok = M._mc_compile(src) === 1;
        const ms = performance.now() - started;
        M._free(src);

        const report = text(TEXT.REPORT);
        const errors = text(TEXT.ERRORS);
        showMessages(report, errors);
        $('out-tokens').textContent  = text(TEXT.TOKENS);
        $('out-ast').textContent     = text(TEXT.AST);
        $('out-symbols').textContent = text(TEXT.SYMBOLS);
        $('out-ir').textContent      = text(TEXT.IR);
        markErrorLines(errors);

        if (ok) {
            program = {
                width: M._mc_width(), height: M._mc_height(),
                fps: M._mc_fps(), duration: M._mc_duration(),
            };
            if (canvas.width !== program.width || canvas.height !== program.height) {
                canvas.width = program.width;
                canvas.height = program.height;
            }
            // Keep the current moment while editing, so a change shows at once.
            if (clock.time > program.duration) clock.time = program.duration;
            if (clock.state === 'finished' && clock.time < program.duration) clock.state = 'paused';
            $('stage-empty').classList.add('hidden');
            $('canvas-info').textContent =
                `${program.width}x${program.height} - ${program.fps} fps - ${program.duration} s`;
            const shapes = (report.match(/IR generation\s+(\d+) shape/) || [])[1] || '?';
            const frames = (report.match(/= (\d+) frames/) || [])[1] || '?';
            setStatus(`Compiled in ${ms.toFixed(1)} ms: ${shapes} shape(s), ${frames} frames`, 'ok');
            render(clock.time);
        } else {
            const count = (errors.match(/(Lexical|Syntax|Semantic) Error:/g) || []).length;
            setStatus(`${count} error(s)` + (program ? ' - the preview shows the last program that compiled' : ''), 'error');
            selectTab('messages');
        }
        setButtons();
    }

    function scheduleCompile() {
        clearTimeout(compileTimer);
        if ($('auto-compile').checked) compileTimer = setTimeout(compile, 350);
    }

    // ---- messages ------------------------------------------------------------

    function escapeHtml(s) {
        return s.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
    }

    function showMessages(report, errors) {
        const lines = (report + errors).split('\n');
        const html = lines.map((line) => {
            const safe = escapeHtml(line);
            const loc = line.match(/^program\.motion:(\d+):(\d+)$/);
            if (loc) {
                return `<span class="loc" data-line="${loc[1]}" data-col="${loc[2]}">${safe}</span>`;
            }
            if (/(Lexical|Syntax|Semantic) Error:|^Compilation failed|error\(s\)$/.test(line)) {
                return `<span class="error">${safe}</span>`;
            }
            if (/^Compilation succeeded/.test(line)) return `<span class="ok">${safe}</span>`;
            return safe;
        });
        $('messages').innerHTML = html.join('\n');
    }

    function markErrorLines(errors) {
        errorLines = new Set();
        const re = /^program\.motion:(\d+):\d+$/gm;
        let m;
        while ((m = re.exec(errors)) !== null) errorLines.add(Number(m[1]));
        updateGutter();
    }

    // Click "program.motion:15:5" -> select that place in the editor.
    $('messages').addEventListener('click', (e) => {
        const target = e.target.closest('.loc');
        if (target) goTo(Number(target.dataset.line), Number(target.dataset.col));
    });

    function goTo(line, col) {
        const lines = editor.value.split('\n');
        let pos = 0;
        for (let i = 0; i < line - 1 && i < lines.length; i++) pos += lines[i].length + 1;
        const lineText = lines[line - 1] || '';
        const start = pos + Math.max(0, Math.min(col - 1, lineText.length));
        editor.focus();
        editor.setSelectionRange(start, pos + lineText.length);
        editor.scrollTop = Math.max(0, (line - 1) * LINE_HEIGHT - editor.clientHeight / 3);
        updateCursor();
    }

    // ---- editor ----------------------------------------------------------------

    function updateGutter() {
        const count = editor.value.split('\n').length;
        let html = '';
        for (let i = 1; i <= count; i++) {
            html += errorLines.has(i) ? `<div class="err">${i}</div>` : `<div>${i}</div>`;
        }
        gutter.innerHTML = html;
        gutter.scrollTop = editor.scrollTop;
    }

    function updateCursor() {
        const before = editor.value.slice(0, editor.selectionStart).split('\n');
        $('cursor-pos').textContent = `${before.length}:${before[before.length - 1].length + 1}`;
    }

    editor.addEventListener('input', () => {
        editedSinceLoad = true;
        updateGutter();
        updateCursor();
        scheduleCompile();
        clearTimeout(saveTimer);
        saveTimer = setTimeout(() => {
            try { localStorage.setItem(STORAGE_KEY, editor.value); } catch (e) { /* storage off */ }
        }, 500);
    });
    editor.addEventListener('scroll', () => { gutter.scrollTop = editor.scrollTop; });
    editor.addEventListener('click', updateCursor);
    editor.addEventListener('keyup', updateCursor);
    editor.addEventListener('keydown', (e) => {
        if (e.key === 'Enter' && (e.ctrlKey || e.metaKey)) {
            e.preventDefault();
            compile();
        } else if (e.key === 'Tab' && !e.shiftKey) {
            e.preventDefault();               // indent instead of leaving the editor
            if (!document.execCommand('insertText', false, '    ')) {
                editor.setRangeText('    ', editor.selectionStart, editor.selectionEnd, 'end');
                editor.dispatchEvent(new Event('input'));
            }
        }
    });

    function loadSource(code, name) {
        editor.value = code;
        exampleName = name || 'animation';
        editedSinceLoad = false;
        editor.scrollTop = 0;
        updateGutter();
        updateCursor();
        restart();
        compile();
    }

    // ---- examples --------------------------------------------------------------

    const examples = window.MOTIONC_EXAMPLES || [];
    const select = $('examples');
    let lastExampleValue = '';
    select.innerHTML = '<option value="">(choose)</option>' + examples
        .map((ex, i) => `<option value="${i}">${escapeHtml(ex.name)}</option>`).join('');
    select.addEventListener('change', () => {
        const ex = examples[Number(select.value)];
        if (!ex) {
            lastExampleValue = '';
            return;
        }
        if (editedSinceLoad && !confirm(`Replace your program with the example "${ex.name}"?`)) {
            select.value = lastExampleValue;
            return;
        }
        lastExampleValue = select.value;
        loadSource(ex.code, ex.name.replace(/^errors\//, ''));
        try { localStorage.setItem(STORAGE_KEY, editor.value); } catch (e) { /* storage off */ }
        editor.focus();
    });

    // ---- shape snippets --------------------------------------------------------

    const SHAPE_TEMPLATES = {
        circle: (name) =>
            `circle ${name} {\n    position(400, 300);\n    radius(50);\n    fill("#00C2FF");\n}`,
        rectangle: (name) =>
            `rectangle ${name} {\n    position(400, 300);\n    size(160, 100);\n    fill("#FF5733");\n}`,
        ellipse: (name) =>
            `ellipse ${name} {\n    position(400, 300);\n    radiusX(100);\n    radiusY(50);\n    fill("#2ECC71");\n}`,
        line: (name) =>
            `line ${name} {\n    start(200, 300);\n    end(600, 300);\n    stroke("#F5E614");\n    strokeWidth(4);\n}`,
        polygon: (name) =>
            `polygon ${name} {\n    position(400, 300);\n    radius(60);\n    corners(5);\n    fill("#9B59B6");\n}`,
    };

    function uniqueShapeName(kind) {
        const base = 'my' + kind[0].toUpperCase() + kind.slice(1);
        let name = base;
        let n = 2;
        while (new RegExp(`\\b${name}\\b`).test(editor.value)) {
            name = `${base}${n++}`;
        }
        return name;
    }

    function insertSnippet(snippet) {
        const start = editor.selectionStart;
        const end = editor.selectionEnd;
        const before = editor.value.slice(0, start);
        const after = editor.value.slice(end);
        const prefix = before.length === 0 ? '' : (before.endsWith('\n\n') ? '' : (before.endsWith('\n') ? '\n' : '\n\n'));
        const suffix = after.length === 0 ? '' : (after.startsWith('\n') ? '' : '\n');
        const text = prefix + snippet + suffix;

        editor.focus();
        if (!document.execCommand('insertText', false, text)) {
            editor.setRangeText(text, start, end, 'end');
            editor.dispatchEvent(new Event('input'));
        }
        return start + prefix.length;
    }

    $('add-shape').addEventListener('change', (e) => {
        const kind = e.target.value;
        const make = SHAPE_TEMPLATES[kind];
        e.target.value = '';
        if (!make || editor.readOnly) return;

        const name = uniqueShapeName(kind);
        const snippetStart = insertSnippet(make(name));
        // Highlight the generated shape name so the user can rename it immediately.
        const nameStart = snippetStart + kind.length + 1;
        editor.setSelectionRange(nameStart, nameStart + name.length);
        updateCursor();
    });

    const ANIMATION_TEMPLATES = {
        move:
            `animate {\n    x: 100 -> 700;\n    duration: 2s;\n    ease: easeInOut;\n    loop: true;\n}`,
        bounce:
            `animate {\n    y: 150 -> 450;\n    duration: 1.5s;\n    ease: easeInOut;\n    loop: true;\n}`,
        rotate:
            `animate {\n    rotate: 0 -> 360;\n    duration: 3s;\n    ease: linear;\n    loop: true;\n}`,
        scale:
            `animate {\n    scale: 1 -> 1.4;\n    duration: 1.5s;\n    ease: easeInOut;\n    loop: true;\n}`,
        fade:
            `animate {\n    opacity: 100 -> 20;\n    duration: 2s;\n    ease: easeInOut;\n    loop: true;\n}`,
        keyframes:
            `animate {\n    ease: easeInOut;\n    loop: true;\n    keyframe 0s { position(150, 300); opacity(100); }\n    keyframe 1.5s { position(400, 150); scale(1.3); }\n    keyframe 3s { position(650, 300); opacity(100); }\n}`,
    };

    function findShapeInsertionPoint(src, pos) {
        const shapeRe = /\b(?:rectangle|circle|ellipse|polygon|line)\s+[A-Za-z_]\w*\s*\{/g;
        const shapes = [];
        let m;
        while ((m = shapeRe.exec(src)) !== null) {
            const openBrace = m.index + m[0].length - 1;
            let depth = 0;
            let closeBrace = -1;
            for (let i = openBrace; i < src.length; i++) {
                if (src[i] === '{') depth++;
                else if (src[i] === '}') {
                    depth--;
                    if (depth === 0) {
                        closeBrace = i;
                        break;
                    }
                }
            }
            if (closeBrace !== -1) {
                shapes.push({ start: m.index, openBrace, closeBrace });
            }
        }
        if (shapes.length === 0) return -1;

        for (const s of shapes) {
            if (pos > s.openBrace && pos <= s.closeBrace) {
                let depth = 0;
                for (let i = s.openBrace; i < pos; i++) {
                    if (src[i] === '{') depth++;
                    else if (src[i] === '}') depth--;
                }
                return depth === 1 ? pos : s.closeBrace;
            }
        }

        let target = shapes[0];
        for (const s of shapes) {
            if (s.start <= pos) target = s;
        }
        return target.closeBrace;
    }

    $('add-animation').addEventListener('change', (e) => {
        const kind = e.target.value;
        const tpl = ANIMATION_TEMPLATES[kind];
        e.target.value = '';
        if (!tpl || editor.readOnly) return;

        const targetPos = findShapeInsertionPoint(editor.value, editor.selectionStart);
        if (targetPos === -1) {
            setStatus('Add a shape first before inserting an animation.', 'error');
            editor.focus();
            return;
        }

        editor.setSelectionRange(targetPos, targetPos);
        const snippet = tpl.split('\n').map((line) => '    ' + line).join('\n');
        insertSnippet(snippet);
        updateCursor();
    });

    // ---- tabs --------------------------------------------------------------------

    function selectTab(name) {
        document.querySelectorAll('#tabs button').forEach((b) => {
            b.classList.toggle('active', b.dataset.tab === name);
        });
        document.querySelectorAll('.tab-body').forEach((body) => {
            body.classList.toggle('hidden', body.id !== `tab-${name}`);
        });
    }
    $('tabs').addEventListener('click', (e) => {
        const b = e.target.closest('button');
        if (b) selectTab(b.dataset.tab);
    });

    // ---- transport -----------------------------------------------------------------

    let scrubbing = false;
    $('btn-play').addEventListener('click', togglePause);
    $('btn-restart').addEventListener('click', restart);
    $('loop').addEventListener('change', (e) => { clock.loop = e.target.checked; });
    $('scrub').addEventListener('input', (e) => {
        if (!program) return;
        scrubbing = true;
        clock.time = (Number(e.target.value) / 1000) * program.duration;
        clock.state = 'paused';
        render(clock.time);
        updateTransport();
    });
    $('scrub').addEventListener('change', () => { scrubbing = false; });

    document.addEventListener('keydown', (e) => {
        const tag = e.target.tagName;
        if (tag === 'TEXTAREA' || tag === 'INPUT' || tag === 'SELECT' || exporting) return;
        if (e.key === ' ') {
            e.preventDefault();
            togglePause();
        } else if (e.key === 'r' || e.key === 'R') {
            restart();
        }
    });

    function updateTransport() {
        const playLabel = clock.state === 'playing' ? 'Pause' : clock.state === 'paused' ? 'Play' : 'Replay';
        if ($('btn-play').textContent !== playLabel) $('btn-play').textContent = playLabel;
        const duration = program ? program.duration : 0;
        $('time').textContent = `${clock.time.toFixed(2)} / ${duration.toFixed(2)} s`;
        if (!scrubbing && duration > 0) $('scrub').value = String(Math.round((clock.time / duration) * 1000));
    }

    // Main loop: real time drives the clock, the clock drives the C renderer.
    let lastNow = performance.now();
    let lastDrawn = -1;
    function frame(now) {
        const dt = Math.min((now - lastNow) / 1000, 0.25);   // ignore long pauses (hidden tab)
        lastNow = now;
        if (!exporting && program) {
            advance(dt);
            if (clock.time !== lastDrawn || clock.state === 'playing') {
                render(clock.time);
                lastDrawn = clock.time;
            }
            updateTransport();
        }
        requestAnimationFrame(frame);
    }

    // ---- export ---------------------------------------------------------------------

    function setButtons() {
        $('btn-gif').disabled = !program || exporting;
        $('btn-video').disabled = !program || exporting || !videoSupport();
        $('btn-compile').disabled = !M || exporting;
    }

    function showDialog(title) {
        cancelRequested = false;
        $('dialog-title').textContent = title;
        $('progress-bar').style.width = '0%';
        $('dialog-text').textContent = '';
        $('overlay').classList.remove('hidden');
    }
    function progress(fraction, message) {
        $('progress-bar').style.width = `${Math.round(fraction * 100)}%`;
        $('dialog-text').textContent = message;
    }
    function hideDialog() { $('overlay').classList.add('hidden'); }
    $('btn-cancel').addEventListener('click', () => { cancelRequested = true; });

    function download(blob, filename) {
        const url = URL.createObjectURL(blob);
        const a = document.createElement('a');
        a.href = url;
        a.download = filename;
        document.body.appendChild(a);
        a.click();
        a.remove();
        setTimeout(() => URL.revokeObjectURL(url), 10000);
    }

    const nextTick = () => new Promise((resolve) => setTimeout(resolve, 0));

    function beginExport(title) {
        exporting = true;
        editor.readOnly = true;            // the program must not change mid-export
        setButtons();
        showDialog(title);
    }
    function endExport() {
        exporting = false;
        editor.readOnly = false;
        hideDialog();
        setButtons();
        render(clock.time);
    }

    // GIF: encoded by the C GIF encoder, a few frames at a time so the page
    // stays responsive and the progress bar moves.
    async function exportGif() {
        if (!program || exporting) return;
        beginExport('Exporting GIF');
        try {
            const total = M._mc_gif_begin();
            if (total < 0) throw new Error('could not start the GIF (out of memory?)');
            const gifFps = M._mc_gif_fps();
            const note = gifFps < program.fps ? ` (GIF: ${gifFps} fps)` : '';
            let done = 0;
            while (done < total) {
                if (cancelRequested) { M._mc_gif_free(); setStatus('GIF export cancelled', ''); return; }
                done = M._mc_gif_add(3);
                if (done < 0) throw new Error('GIF encoding failed (out of memory?)');
                progress(done / total, `frame ${done} / ${total}${note}`);
                await nextTick();
            }
            const ptr = M._mc_gif_finish();
            const size = M._mc_gif_size();
            if (!ptr) throw new Error('could not finish the GIF');
            const bytes = heap().slice(ptr, ptr + size);      // copy out of WebAssembly memory
            M._mc_gif_free();
            download(new Blob([bytes], { type: 'image/gif' }), `${exampleName}.gif`);
            setStatus(`Exported ${exampleName}.gif: ${total} frames, ${(size / 1024).toFixed(0)} KB`, 'ok');
        } catch (err) {
            setStatus(`GIF export failed: ${err.message}`, 'error');
        } finally {
            endExport();
        }
    }

    // Video: the browser's MediaRecorder records the canvas while the
    // animation plays once in real time. MP4 where the browser supports it
    // (recent Chrome/Edge/Safari), otherwise WebM.
    const VIDEO_TYPES = ['video/mp4;codecs=avc1', 'video/mp4', 'video/webm;codecs=vp9',
                         'video/webm;codecs=vp8', 'video/webm'];
    function videoType() {
        if (!window.MediaRecorder || !canvas.captureStream) return null;
        return VIDEO_TYPES.find((t) => MediaRecorder.isTypeSupported(t)) || null;
    }
    function videoSupport() { return videoType() !== null; }

    async function exportVideo() {
        if (!program || exporting) return;
        const type = videoType();
        if (!type) { setStatus('This browser cannot record video; use Export GIF', 'error'); return; }
        const ext = type.startsWith('video/mp4') ? 'mp4' : 'webm';
        beginExport(`Recording ${ext.toUpperCase()} video`);

        const stream = canvas.captureStream(program.fps);
        const pixels = program.width * program.height;
        const recorder = new MediaRecorder(stream, {
            mimeType: type,
            videoBitsPerSecond: Math.min(16e6, Math.max(2e6, pixels * program.fps * 0.15)),
        });
        const chunks = [];
        recorder.ondataavailable = (e) => { if (e.data.size > 0) chunks.push(e.data); };
        const stopped = new Promise((resolve) => { recorder.onstop = resolve; });

        render(0);
        recorder.start();
        const start = performance.now();
        let cancelled = false;
        await new Promise((resolve) => {
            function step() {
                const t = (performance.now() - start) / 1000;
                if (cancelRequested) { cancelled = true; resolve(); return; }
                if (t >= program.duration) {
                    render(program.duration);          // the final frame, held briefly
                    setTimeout(resolve, 200);
                    return;
                }
                render(t);
                progress(t / program.duration,
                         `${t.toFixed(1)} / ${program.duration.toFixed(1)} s - recording in real time, keep this tab open`);
                requestAnimationFrame(step);
            }
            requestAnimationFrame(step);
        });
        recorder.stop();
        await stopped;
        stream.getTracks().forEach((track) => track.stop());

        if (cancelled) {
            setStatus('Video export cancelled', '');
        } else {
            const blob = new Blob(chunks, { type: type.split(';')[0] });
            download(blob, `${exampleName}.${ext}`);
            setStatus(`Exported ${exampleName}.${ext}: ${(blob.size / 1024).toFixed(0)} KB`, 'ok');
        }
        endExport();
    }

    $('btn-gif').addEventListener('click', exportGif);
    $('btn-video').addEventListener('click', exportVideo);
    $('btn-compile').addEventListener('click', compile);
    $('auto-compile').addEventListener('change', (e) => { if (e.target.checked) compile(); });

    // ---- start-up ------------------------------------------------------------------------

    function setStatus(message, kind) {
        const s = $('status');
        s.textContent = message;
        s.className = kind || '';
    }

    setButtons();
    const type = videoType();
    if (type) $('btn-video').title = `Record the animation as ${type.startsWith('video/mp4') ? 'MP4' : 'WebM'} video`;

    createMotionC().then((module) => {
        M = module;
        window.motionc = { module: M, compile, clock, render };   // for debugging and tests
        let saved = null;
        try { saved = localStorage.getItem(STORAGE_KEY); } catch (e) { /* storage off */ }
        if (saved && saved.trim() !== '') {
            loadSource(saved, 'animation');
        } else if (examples.length > 0) {
            select.value = '0';
            lastExampleValue = '0';
            loadSource(examples[0].code, examples[0].name);
        }
        requestAnimationFrame(frame);
    }).catch((err) => {
        setStatus(`Could not load the compiler: ${err}`, 'error');
    });
})();
