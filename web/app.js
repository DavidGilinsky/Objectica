// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          web/app.js
// Purpose:       The review pages: the nights on record, a night, and an
//                object's frames blinked around a fixed point of sky.
// Created:       2026-12-14
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// One document, 3 views, chosen by what follows '#' in the address:
//   #/            the nights on record
//   #/night/<id>  a night: its objects and its frames
//   #/track/<id>  an object on a night: its frames blinked
//   #/reports     the reports built from what was accepted
//   #/report/<id> a report: what the checks found, and its text
//
// Looking needs no sign-in. Signed in, a person can accept or reject an
// object's night or any 1 of its positions; each decision goes to the
// server at once and is recorded with their name.
//
// Everything shown comes from the server's JSON paths and is put on the
// page as text, never as markup: names of objects and files come from
// files on disk and are not trusted to be harmless.
//
// Units, as the server gives them: degrees on the sky, arcseconds for
// residuals, picture pixels for positions in a picture.
'use strict';

const view = document.getElementById('view');
const crumbs = document.getElementById('crumbs');
const svgNs = 'http://www.w3.org/2000/svg';
// What the open view must stop when another view replaces it.
let leaveView = null;
// The name of the user signed in, or null.
let signedIn = null;

// An element with attributes and children. A child that is a string
// becomes text. The attribute 'text' sets the element's text.
function el(tag, attrs, ...children) {
    const node = document.createElement(tag);
    for (const [name, value] of Object.entries(attrs || {})) {
        if (name === 'text') {
            node.textContent = value;
        } else if (name === 'class') {
            node.className = value;
        } else if (value !== null && value !== undefined && value !== false) {
            node.setAttribute(name, value === true ? '' : value);
        }
    }
    for (const child of children) {
        if (child !== null && child !== undefined) {
            node.append(child);
        }
    }
    return node;
}

// An SVG element with attributes.
function svg(tag, attrs) {
    const node = document.createElementNS(svgNs, tag);
    for (const [name, value] of Object.entries(attrs || {})) {
        node.setAttribute(name, value);
    }
    return node;
}

// A number with `digits` decimals, or a dash when there is none.
function fixed(value, digits) {
    return typeof value === 'number' && isFinite(value)
        ? value.toFixed(digits) : '–';
}

// A number with its sign always shown, or a dash.
function signed(value, digits) {
    if (typeof value !== 'number' || !isFinite(value)) {
        return '–';
    }
    return (value >= 0 ? '+' : '−') + Math.abs(value).toFixed(digits);
}

// The time of day of "2026-04-08T03:36:38.371", to the second.
function clock(utc) {
    const at = typeof utc === 'string' ? utc.indexOf('T') : -1;
    return at < 0 ? (utc || '–') : utc.slice(at + 1, at + 9);
}

// Asks the server for JSON. Throws an Error carrying the server's own
// words, and the answer's status as its `status`, when the answer is not a
// success.
async function ask(path) {
    const answer = await fetch(path, {headers: {Accept: 'application/json'}});
    let body = null;
    try {
        body = await answer.json();
    } catch (failure) {
        body = null;
    }
    if (!answer.ok) {
        const failure = new Error(body && body.error ? body.error
            : 'the server answered ' + answer.status);
        failure.status = answer.status;
        throw failure;
    }
    return body;
}

// Sends a change to the server as JSON. The header marks the request as
// coming from these pages; the server refuses a change without it. Throws
// an Error carrying the server's own words when the answer is not a
// success.
async function send(path, body) {
    const answer = await fetch(path, {
        method: 'POST',
        headers: {'Content-Type': 'application/json',
            'X-Objectica-Request': '1', Accept: 'application/json'},
        body: JSON.stringify(body || {}),
    });
    let said = null;
    try {
        said = await answer.json();
    } catch (failure) {
        said = null;
    }
    if (!answer.ok) {
        throw new Error(said && said.error ? said.error
            : 'the server answered ' + answer.status);
    }
    return said;
}

// A decision as a small colored word, or a dash for none.
function decisionTag(decision) {
    if (decision === 'accept') {
        return tag('accepted', 'good');
    }
    if (decision === 'reject') {
        return tag('rejected', 'bad');
    }
    return el('span', {class: 'muted', text: '–'});
}

// Draws the account corner: who is signed in and a way out, or the form
// to sign in. Signing in or out shows the open view again, since what it
// offers depends on it.
function drawAccount() {
    const box = document.getElementById('account');
    if (signedIn) {
        const out = el('button', {type: 'button', text: 'Sign out'});
        out.addEventListener('click', async () => {
            try {
                await send('/api/logout');
            } catch (failure) {
                // Signed out here whatever the server said.
            }
            signedIn = null;
            drawAccount();
            route();
        });
        box.replaceChildren(el('span', {class: 'muted',
            text: 'Signed in as ' + signedIn}), out);
        return;
    }
    const name = el('input', {type: 'text', name: 'user',
        autocomplete: 'username', 'aria-label': 'User', placeholder: 'user'});
    const password = el('input', {type: 'password', name: 'password',
        autocomplete: 'current-password', 'aria-label': 'Password',
        placeholder: 'password'});
    const said = el('span', {class: 'muted', role: 'status'});
    const form = el('form', {}, name, password,
        el('button', {type: 'submit', text: 'Sign in'}), said);
    form.addEventListener('submit', async event => {
        event.preventDefault();
        said.textContent = 'Checking…';
        try {
            const answer = await send('/api/login', {user: name.value,
                password: password.value});
            signedIn = answer.user;
            drawAccount();
            showVersion();
            route();
        } catch (failure) {
            password.value = '';
            said.textContent = failure.message;
        }
    });
    box.replaceChildren(form);
}

// Replaces the view's content and moves focus to it, so a screen reader
// starts at the new page.
function show(...nodes) {
    view.replaceChildren(...nodes);
    view.focus({preventScroll: true});
    window.scrollTo(0, 0);
}

// Sets the trail of links under the title. Each part is [text, address];
// the last has no address.
function trail(parts) {
    crumbs.replaceChildren();
    for (const [text, address] of parts) {
        crumbs.append(el('span', {text: '›', 'aria-hidden': 'true'}));
        crumbs.append(address ? el('a', {href: address, text: text})
            : el('span', {text: text}));
    }
}

// A table from column descriptions and rows. A column is
// {head, num, cell(row)}; cell returns a string or a node.
function table(columns, rows, rowAttrs) {
    const head = el('tr', {});
    for (const c of columns) {
        head.append(el('th', {class: c.num ? 'num' : '', scope: 'col',
            text: c.head}));
    }
    const body = el('tbody', {});
    for (const row of rows) {
        const tr = el('tr', rowAttrs ? rowAttrs(row) : {});
        for (const c of columns) {
            const value = c.cell(row);
            const td = el('td', {class: (c.num ? 'num ' : '') +
                (c.wrap ? 'wrap' : '')});
            td.append(value === null || value === undefined ? '–' : value);
            tr.append(td);
        }
        body.append(tr);
    }
    return el('div', {class: 'scroll'},
        el('table', {}, el('thead', {}, head), body));
}

// A list of figures with their labels.
function facts(pairs) {
    const list = el('ul', {class: 'facts'});
    for (const [figure, label] of pairs) {
        list.append(el('li', {},
            el('span', {class: 'figure', text: figure}),
            el('span', {class: 'label', text: label})));
    }
    return list;
}

// A small colored word.
function tag(text, kind) {
    return el('span', {class: 'tag ' + (kind || ''), text: text});
}

// The ratio of scatter to claimed uncertainty, colored by how far it is
// from 1, which is what it should be.
function ratioTag(ratio) {
    if (typeof ratio !== 'number') {
        return '–';
    }
    const kind = ratio <= 1.25 ? 'good' : (ratio <= 1.6 ? 'warn' : 'bad');
    return tag(ratio.toFixed(2), kind);
}

// ---- The nights on record -------------------------------------------------

// Lists every night, newest first.
async function showNights() {
    trail([]);
    const data = await ask('/api/nights');
    const nights = data.nights;
    const title = el('h1', {text: 'Nights on record'});
    if (nights.length === 0) {
        show(title, el('p', {class: 'notice', text:
            'No night is on record yet. Record one with "objectica night".'}));
        return;
    }
    const lede = el('p', {class: 'lede', text:
        'Each row is 1 sequence: 1 field, rig, night and filter. The ratio ' +
        'is scatter over claimed uncertainty for the known objects ' +
        'measured; 1 means the claims are right.'});
    show(title, lede, table([
        {head: 'Night', cell: n => el('a', {href: '#/night/' + n.id,
            text: n.night || '(no date)'})},
        {head: 'Field', cell: n => n.field},
        {head: 'Rig', cell: n => n.rig},
        {head: 'Filter', cell: n => n.filter},
        {head: 'Frames', num: true, cell: n => String(n.frames)},
        {head: 'Solved', num: true, cell: n => String(n.solved)},
        {head: 'Objects', num: true,
            cell: n => n.objects === null ? '–' : String(n.objects)},
        {head: 'Positions kept', num: true,
            cell: n => n.objects === null ? '–' : String(n.positions)},
        {head: 'Ratio', num: true, cell: n => ratioTag(n.scatter_ratio)},
    ], nights));
}

// ---- A night --------------------------------------------------------------

// Shows a night: its summary, its objects and its frames.
async function showNight(id) {
    const data = await ask('/api/nights/' + id);
    const n = data.night;
    trail([[n.night + ' ' + n.field, null]]);
    const unsolved = data.frames.filter(f => f.solved !== 1).length;
    const nodes = [
        el('h1', {text: n.field + ', ' + n.night}),
        el('p', {class: 'lede', text: n.rig + ', filter ' + n.filter +
            (typeof n.exposure_s === 'number'
                ? ', ' + n.exposure_s.toFixed(0) + ' s exposures' : '')}),
        facts([
            [String(n.frames), 'frames'],
            [String(n.solved), 'with a plate solution'],
            [n.objects === null ? '–' : String(n.objects), 'known objects'],
            [n.objects === null ? '–' : String(n.positions), 'positions kept'],
            [fixed(n.scatter_ratio, 2), 'scatter over claim (1 is right)'],
            [typeof n.clock_s === 'number'
                ? signed(n.clock_s, 1) + ' ± ' + fixed(n.clock_sigma_s, 1) + ' s'
                : '–', 'clock offset the objects imply'],
        ]),
    ];
    nodes.push(el('h2', {text: 'Known objects'}));
    if (data.tracks.length === 0) {
        nodes.push(el('p', {class: 'notice', text: n.objects === null
            ? 'Known objects were not measured for this night.'
            : 'No known object was predicted in these frames.'}));
    } else {
        nodes.push(el('p', {class: 'lede', text:
            'Brightest predicted first. Residuals are measured less ' +
            'predicted, in arcseconds, along and across the direction of ' +
            'motion; the scatter is about the track\'s own mean.'}));
        nodes.push(table([
            {head: 'Object', cell: t => el('a', {href: '#/track/' + t.id,
                text: t.name || t.object})},
            {head: 'V', num: true, cell: t => fixed(t.pred_v, 1)},
            {head: '″/min', num: true, cell: t => fixed(t.rate, 2)},
            {head: 'Predicted', num: true, cell: t => String(t.predicted)},
            {head: 'Found', num: true, cell: t => String(t.found)},
            {head: 'Kept', num: true, cell: t => String(t.kept)},
            {head: 'Mean along', num: true, cell: t => signed(t.mean_along, 2)},
            {head: 'Mean across', num: true,
                cell: t => signed(t.mean_across, 2)},
            {head: 'Scatter along', num: true,
                cell: t => fixed(t.rms_along, 2)},
            {head: 'Scatter across', num: true,
                cell: t => fixed(t.rms_across, 2)},
            {head: 'Decision', cell: t => decisionTag(t.decision)},
            {head: '', cell: t => t.neo === 1 ? tag('near-Earth', 'warn')
                : ''},
        ], data.tracks, t => ({class: 'pick', 'data-go': '#/track/' + t.id})));
    }
    nodes.push(el('h2', {text: 'Frames'}));
    if (unsolved > 0) {
        nodes.push(el('p', {class: 'notice', text: unsolved +
            (unsolved === 1 ? ' frame has' : ' frames have') +
            ' no plate solution; the reason is given in its row.'}));
    }
    nodes.push(table([
        {head: 'Mid-exposure (UTC)', cell: f => clock(f.mid_utc)},
        {head: 'Solution', cell: f => f.solved === 1
            ? tag('solved', 'good') : tag('not solved', 'bad')},
        {head: 'Stars matched', num: true,
            cell: f => f.stars_matched === null ? '–' : String(f.stars_matched)},
        {head: 'Scatter ″', num: true, cell: f =>
            typeof f.rms_ra_arcsec === 'number'
                ? fixed(Math.hypot(f.rms_ra_arcsec, f.rms_dec_arcsec) /
                    Math.SQRT2, 2) : '–'},
        {head: 'Star width px', num: true, cell: f => fixed(f.fwhm_px, 1)},
        {head: 'Limiting mag', num: true, cell: f => fixed(f.limiting_mag, 1)},
        {head: 'Timing', cell: f => f.timing_suspect === 1
            ? tag('suspect', 'warn') : ''},
        {head: 'Frame, or why it was not solved', wrap: true,
            cell: f => f.solved === 1 ? f.name : (f.reason || f.name)},
    ], data.frames));
    show(...nodes);
    view.querySelectorAll('tr.pick').forEach(row => {
        row.addEventListener('click', event => {
            if (!event.target.closest('a')) {
                location.hash = row.dataset.go;
            }
        });
    });
}

// ---- An object on a night -------------------------------------------------

// The address of a frame's picture or of the list of what is in it.
function pictureAddress(kind, frame, place, size) {
    return '/api/frames/' + frame + '/' + kind + '?ra=' +
        place.ra.toFixed(7) + '&dec=' + place.dec.toFixed(7) +
        '&size=' + size + (kind === 'cutout' ? '&stretch=12' : '');
}

// The known objects among a picture's items that the brightness cutoff
// hides: any but the page's own object whose predicted V is fainter than
// the cutoff. With no cutoff, none.
function hiddenObjects(items, shown) {
    const hidden = new Set();
    if (shown.faintest === null) {
        return hidden;
    }
    for (const item of items) {
        if (item.kind === 'predicted' && item.object !== shown.own &&
            item.pred_v !== null && item.pred_v > shown.faintest) {
            hidden.add(item.object);
        }
    }
    return hidden;
}

// The words of a known object's label: its name or designation and, when
// detail is asked for, its predicted V and its motion.
function labelText(item, shown) {
    let text = item.label || item.object;
    if (shown.detail) {
        if (item.pred_v !== null) {
            text += '  V ' + item.pred_v.toFixed(1);
        }
        if (item.rate !== null && item.pa !== null) {
            text += '  ' + item.rate.toFixed(2) + '″/min toward ' +
                item.pa.toFixed(0) + '°';
        }
    }
    return text;
}

// The marks of 1 picture, drawn as SVG over it. Each kind has its own
// shape as well as its own color, so that neither is needed alone.
// `shown` says which kinds and labels are drawn, and `tracks` gives the
// page of each other object by its designation, so that its label opens
// it.
function drawMarks(layer, items, shown, tracks) {
    layer.replaceChildren();
    const hidden = hiddenObjects(items, shown);
    for (const item of items) {
        if (!shown[item.kind] || hidden.has(item.object)) {
            continue;
        }
        const x = item.x + 0.5;
        const y = item.y + 0.5;
        if (item.kind === 'predicted') {
            layer.append(svg('circle', {cx: x, cy: y, r: 7, fill: 'none',
                stroke: 'var(--mark-predicted)', 'stroke-width': 0.9}));
            if (shown.label) {
                const label = svg('text', {x: x + 9, y: y - 7,
                    fill: 'var(--mark-predicted)', 'font-size': 8});
                label.textContent = labelText(item, shown);
                const page = tracks && item.object !== shown.own
                    ? tracks[item.object] : null;
                if (page) {
                    label.setAttribute('class', 'opens');
                    label.setAttribute('tabindex', '0');
                    label.setAttribute('role', 'link');
                    const open = () => {
                        location.hash = '#/track/' + page;
                    };
                    label.addEventListener('click', open);
                    label.addEventListener('keydown', event => {
                        if (event.key === 'Enter') {
                            open();
                        }
                    });
                }
                layer.append(label);
            }
        } else if (item.kind === 'measured') {
            for (const [dx, dy] of [[1, 0], [-1, 0], [0, 1], [0, -1]]) {
                layer.append(svg('line', {x1: x + 3 * dx, y1: y + 3 * dy,
                    x2: x + 6.5 * dx, y2: y + 6.5 * dy,
                    stroke: 'var(--mark-measured)', 'stroke-width': 0.9}));
            }
        } else if (item.kind === 'star') {
            layer.append(svg('rect', {x: x - 4, y: y - 4, width: 8,
                height: 8, fill: 'none', stroke: 'var(--mark-star)',
                'stroke-width': 0.6}));
        } else {
            layer.append(svg('path', {d: 'M' + x + ' ' + (y - 4.5) + 'L' +
                (x + 4.5) + ' ' + y + 'L' + x + ' ' + (y + 4.5) + 'L' +
                (x - 4.5) + ' ' + y + 'Z', fill: 'none',
                stroke: 'var(--mark-source)', 'stroke-width': 0.6}));
        }
    }
}

// The same marks painted on a canvas over a picture already drawn there,
// for saving the view as an image. `zoom` is canvas pixels to a picture
// pixel.
function paintMarks(context, items, shown, zoom) {
    const colors = getComputedStyle(document.documentElement);
    const color = name => colors.getPropertyValue(name).trim() || '#fff';
    const hidden = hiddenObjects(items, shown);
    context.save();
    context.scale(zoom, zoom);
    for (const item of items) {
        if (!shown[item.kind] || hidden.has(item.object)) {
            continue;
        }
        const x = item.x + 0.5;
        const y = item.y + 0.5;
        context.beginPath();
        if (item.kind === 'predicted') {
            context.strokeStyle = color('--mark-predicted');
            context.lineWidth = 0.9;
            context.arc(x, y, 7, 0, 2 * Math.PI);
            context.stroke();
            if (shown.label) {
                context.fillStyle = color('--mark-predicted');
                context.font = '8px sans-serif';
                context.fillText(labelText(item, shown), x + 9, y - 7);
            }
        } else if (item.kind === 'measured') {
            context.strokeStyle = color('--mark-measured');
            context.lineWidth = 0.9;
            for (const [dx, dy] of [[1, 0], [-1, 0], [0, 1], [0, -1]]) {
                context.moveTo(x + 3 * dx, y + 3 * dy);
                context.lineTo(x + 6.5 * dx, y + 6.5 * dy);
            }
            context.stroke();
        } else if (item.kind === 'star') {
            context.strokeStyle = color('--mark-star');
            context.lineWidth = 0.6;
            context.strokeRect(x - 4, y - 4, 8, 8);
        } else {
            context.strokeStyle = color('--mark-source');
            context.lineWidth = 0.6;
            context.moveTo(x, y - 4.5);
            context.lineTo(x + 4.5, y);
            context.lineTo(x, y + 4.5);
            context.lineTo(x - 4.5, y);
            context.closePath();
            context.stroke();
        }
    }
    context.restore();
}

// A plot of the residuals along (filled circles) and across (open
// squares) the motion, frame by frame, with a line at the frame shown.
function residualPlot(frames, current) {
    const width = 520;
    const height = 190;
    const left = 44;
    const right = 10;
    const top = 14;
    const bottom = 26;
    const values = [];
    for (const f of frames) {
        for (const v of [f.res_along, f.res_across]) {
            if (typeof v === 'number') {
                values.push(Math.abs(v));
            }
        }
    }
    const reach = Math.max(0.5, Math.ceil(Math.max(0, ...values) * 2.2) / 2);
    const plot = svg('svg', {viewBox: '0 0 ' + width + ' ' + height,
        class: 'plot', role: 'img', 'aria-label':
        'Residuals along and across the motion, in arcseconds, by frame'});
    const xOf = i => left + (frames.length < 2 ? 0.5
        : i / (frames.length - 1)) * (width - left - right);
    const yOf = v => top + (1 - (v + reach) / (2 * reach)) *
        (height - top - bottom);
    plot.append(svg('line', {x1: left, y1: top, x2: left,
        y2: height - bottom, class: 'axis'}));
    plot.append(svg('line', {x1: left, y1: yOf(0), x2: width - right,
        y2: yOf(0), class: 'zero'}));
    for (const v of [reach, 0, -reach]) {
        const label = svg('text', {x: left - 6, y: yOf(v) + 4,
            'text-anchor': 'end'});
        label.textContent = (v > 0 ? '+' : '') + v.toFixed(1) + '″';
        plot.append(label);
    }
    const cursor = svg('line', {x1: xOf(current), y1: top, x2: xOf(current),
        y2: height - bottom, class: 'cursor'});
    plot.append(cursor);
    frames.forEach((f, i) => {
        if (typeof f.res_along === 'number') {
            plot.append(svg('circle', {cx: xOf(i), cy: yOf(f.res_along),
                r: 3.2, class: 'along'}));
        }
        if (typeof f.res_across === 'number') {
            plot.append(svg('rect', {x: xOf(i) - 3, y: yOf(f.res_across) - 3,
                width: 6, height: 6, class: 'across'}));
        }
    });
    const key = svg('text', {x: left + 4, y: height - 8});
    key.textContent = '● along the motion   □ across it   (kept or not)';
    plot.append(key);
    plot.moveCursor = i => {
        cursor.setAttribute('x1', xOf(i));
        cursor.setAttribute('x2', xOf(i));
    };
    return plot;
}

// Shows an object on a night: the blink viewer, its controls, the
// residual plot and the table of positions.
async function showTrack(id) {
    const data = await ask('/api/tracks/' + id);
    const t = data.track;
    const night = data.night;
    trail([[night.night + ' ' + night.field, '#/night/' + night.id],
        [t.name || t.object, null]]);
    // The frames the object can be shown in: those with a solved table.
    const frames = data.positions.filter(p => p.frame_id !== null);
    const head = [
        el('h1', {text: (t.name || t.object) + ', ' + night.night}),
        el('p', {class: 'lede', text: night.field + ', ' + night.rig +
            '. Predicted V ' + fixed(t.pred_v, 1) + ', moving ' +
            fixed(t.rate, 2) + '″ a minute. Found in ' + t.found + ' of ' +
            t.predicted + ' frames; ' + t.kept + ' positions kept.'}),
    ];
    if (frames.length === 0) {
        show(...head, el('p', {class: 'notice', text:
            'None of this object\'s frames has a plate solution on record, ' +
            'so there is nothing to show.'}));
        return;
    }

    // A fixed point of sky to hold still: the middle of the predicted
    // places. Right ascension is unwrapped about the first frame's.
    const ra0 = frames[0].pred_ra;
    const unwrap = ra => ra - ra0 > 180 ? ra - 360
        : (ra - ra0 < -180 ? ra + 360 : ra);
    const ras = frames.map(f => unwrap(f.pred_ra));
    const decs = frames.map(f => f.pred_dec);
    const middle = {
        ra: ((Math.min(...ras) + Math.max(...ras)) / 2 + 360) % 360,
        dec: (Math.min(...decs) + Math.max(...decs)) / 2,
    };
    const cosDec = Math.cos(middle.dec * Math.PI / 180);
    const spanArcsec = 3600 * Math.max(
        (Math.max(...ras) - Math.min(...ras)) * cosDec,
        Math.max(...decs) - Math.min(...decs));

    // The scale of a picture pixel, from the first frame's own answer;
    // then a picture wide enough for the whole path and some sky around.
    const probe = await ask(pictureAddress('overlay', frames[0].frame_id,
        middle, 64));
    const scale = probe.picture.arcsec_per_pixel || 1;
    const sizeFor = span => Math.min(640,
        Math.max(192, 32 * Math.ceil((span / scale + 120) / 32)));
    const state = {
        index: 0,
        playing: false,
        timer: null,
        rate: 3,
        zoom: 2,
        hold: 'stars',
        shown: {predicted: true, measured: true, star: false, source: false,
            label: true, detail: false, faintest: null, own: t.object},
        size: sizeFor(spanArcsec),
        pictures: [],
        marks: [],
    };

    // The pages of the night's other objects, by designation, so that a
    // label in a picture opens the object it names.
    const otherTracks = {};
    try {
        for (const other of (await ask('/api/nights/' + night.id)).tracks) {
            otherTracks[other.object] = other.id;
        }
    } catch (failure) {
        // Without the list the labels are words only.
    }

    const image = el('img', {alt: ''});
    const layer = svg('svg', {});
    const wait = el('div', {class: 'wait', text: 'Loading pictures…'});
    const stage = el('div', {class: 'stage', tabindex: '0', role: 'group',
        'aria-label': 'Blink viewer. Space plays or pauses; the left and ' +
        'right arrows step a frame.'}, image, layer, wait);
    const captionLeft = el('span', {});
    const captionRight = el('span', {class: 'muted'});
    const play = el('button', {class: 'main', type: 'button', text: 'Play'});
    const slider = el('input', {type: 'range', class: 'wide', min: '0',
        max: String(frames.length - 1), step: '1', value: '0',
        'aria-label': 'Frame'});
    const plot = residualPlot(frames, 0);
    const rows = [];

    // Sizes the picture and its marks for the zoom chosen.
    function fit() {
        const shownSize = state.size * state.zoom;
        image.width = shownSize;
        image.height = shownSize;
        layer.setAttribute('width', shownSize);
        layer.setAttribute('height', shownSize);
        layer.setAttribute('viewBox', '0 0 ' + state.size + ' ' + state.size);
    }

    // Shows frame i: its picture, marks, caption, and its row and place in
    // the plot.
    function go(i) {
        state.index = (i + frames.length) % frames.length;
        const f = frames[state.index];
        // A frame whose picture could not be made shows as a blank
        // square of the same size.
        const picture = state.pictures[state.index];
        if (picture) {
            image.src = picture.src;
        }
        image.style.visibility = picture ? 'visible' : 'hidden';
        image.alt = 'Frame ' + (state.index + 1) + ' of ' + frames.length +
            ', ' + clock(f.utc) + ' UTC, object ' + f.outcome;
        drawMarks(layer, state.marks[state.index] || [], state.shown,
            otherTracks);
        captionLeft.textContent = 'Frame ' + (state.index + 1) + ' of ' +
            frames.length + '   ' + clock(f.utc) + ' UTC';
        captionRight.textContent = f.outcome + (f.kept === 1 ? ', kept'
            : (f.outcome === 'found' ? ', not kept' : ''));
        slider.value = String(state.index);
        plot.moveCursor(state.index);
        rows.forEach((row, k) => row.classList.toggle('now',
            k === state.index));
    }

    // Starts or stops the blinking.
    function setPlaying(on) {
        state.playing = on;
        play.textContent = on ? 'Pause' : 'Play';
        play.setAttribute('aria-pressed', on ? 'true' : 'false');
        clearInterval(state.timer);
        state.timer = on ? setInterval(() => go(state.index + 1),
            1000 / state.rate) : null;
    }

    // Fetches every frame's picture and marks for the way of holding
    // chosen, then shows the frame that was open.
    async function load() {
        setPlaying(false);
        wait.hidden = false;
        fit();
        const size = state.size;
        const placeOf = f => state.hold === 'stars' ? middle
            : {ra: f.pred_ra, dec: f.pred_dec};
        let done = 0;
        const jobs = frames.map(async (f, k) => {
            const place = placeOf(f);
            const picture = new Image();
            const loaded = new Promise(resolve => {
                picture.onload = () => resolve(true);
                picture.onerror = () => resolve(false);
            });
            picture.src = pictureAddress('cutout', f.frame_id, place, size);
            let marks = [];
            try {
                marks = (await ask(pictureAddress('overlay', f.frame_id,
                    place, size))).items;
            } catch (failure) {
                marks = [];
            }
            const ok = await loaded;
            state.pictures[k] = ok ? picture : null;
            state.marks[k] = marks;
            done += 1;
            wait.textContent = 'Loading pictures… ' + done + ' of ' +
                frames.length;
        });
        await Promise.all(jobs);
        // With no picture at all there is nothing to blink, and the
        // likely reason is said; with some, the rest are simply blank.
        const missing = state.pictures.filter(p => !p).length;
        if (missing === frames.length) {
            wait.textContent = 'No picture could be made: are the ' +
                'frames\' files where they were when the night was ' +
                'recorded?';
        } else {
            wait.hidden = true;
        }
        go(state.index);
    }

    play.addEventListener('click', () => setPlaying(!state.playing));
    slider.addEventListener('input', () => {
        setPlaying(false);
        go(Number(slider.value));
    });
    const step = by => {
        setPlaying(false);
        go(state.index + by);
    };
    const onKey = event => {
        if (event.target.closest('input, select, button, a')) {
            return;
        }
        if (event.key === ' ') {
            event.preventDefault();
            setPlaying(!state.playing);
        } else if (event.key === 'ArrowRight') {
            event.preventDefault();
            step(1);
        } else if (event.key === 'ArrowLeft') {
            event.preventDefault();
            step(-1);
        } else if (signedIn && (event.key === 'a' || event.key === 'x')) {
            // Signed in: a accepts and x rejects the position shown.
            decide(frames[state.index], event.key === 'a' ? 'accept'
                : 'reject', '');
        }
    };
    document.addEventListener('keydown', onKey);
    leaveView = () => {
        clearInterval(state.timer);
        document.removeEventListener('keydown', onKey);
    };

    // A labelled range input that calls `change` with its number.
    const range = (label, min, max, stepBy, value, change) => {
        const input = el('input', {type: 'range', min: String(min),
            max: String(max), step: String(stepBy), value: String(value)});
        input.addEventListener('input', () => change(Number(input.value)));
        return el('label', {}, label, input);
    };
    // A labelled checkbox that calls `change` with whether it is on.
    const check = (label, on, change, keyColor) => {
        const input = el('input', {type: 'checkbox', checked: on});
        input.addEventListener('change', () => change(input.checked));
        return el('label', {}, input, label);
    };
    const look = {bright: 1, contrast: 1, invert: false};
    const applyLook = () => {
        image.style.filter = 'brightness(' + look.bright + ') contrast(' +
            look.contrast + ')' + (look.invert ? ' invert(1)' : '');
    };
    const zoom = el('select', {'aria-label': 'Zoom'},
        ...[1, 2, 3, 4].map(z => el('option', {value: String(z),
            selected: z === state.zoom, text: z + '×'})));
    zoom.addEventListener('change', () => {
        state.zoom = Number(zoom.value);
        fit();
    });
    const hold = el('select', {'aria-label': 'What stays still'},
        el('option', {value: 'stars', selected: true,
            text: 'Stars stay still'}),
        el('option', {value: 'object', text: 'Object stays still'}));
    hold.addEventListener('change', () => {
        state.hold = hold.value;
        state.size = state.hold === 'stars' ? sizeFor(spanArcsec)
            : sizeFor(0);
        load();
    });
    const marksRow = el('div', {class: 'row'},
        el('span', {class: 'muted', text: 'Mark:'}),
        check('predicted (circle)', true, on => {
            state.shown.predicted = on;
            go(state.index);
        }),
        check('measured (cross)', true, on => {
            state.shown.measured = on;
            go(state.index);
        }),
        check('reference stars (square)', false, on => {
            state.shown.star = on;
            go(state.index);
        }),
        check('other sources (diamond)', false, on => {
            state.shown.source = on;
            go(state.index);
        }));
    // What is written beside a known object, and which of the other
    // known objects are marked at all.
    const cutoff = el('select', {'aria-label': 'Faintest other known ' +
        'object marked'},
        el('option', {value: '', selected: true, text: 'all'}),
        ...[16, 17, 18, 19, 20, 21].map(v => el('option',
            {value: String(v), text: 'V ' + v + ' and brighter'})));
    cutoff.addEventListener('change', () => {
        state.shown.faintest = cutoff.value === '' ? null
            : Number(cutoff.value);
        go(state.index);
    });
    const save = el('button', {type: 'button', text: 'Save this view'});
    save.addEventListener('click', () => {
        const picture = state.pictures[state.index];
        if (!picture) {
            return;
        }
        const canvas = document.createElement('canvas');
        canvas.width = state.size * state.zoom;
        canvas.height = state.size * state.zoom;
        const context = canvas.getContext('2d');
        context.imageSmoothingEnabled = false;
        context.filter = image.style.filter || 'none';
        context.drawImage(picture, 0, 0, canvas.width, canvas.height);
        context.filter = 'none';
        paintMarks(context, state.marks[state.index] || [], state.shown,
            state.zoom);
        canvas.toBlob(blob => {
            if (!blob) {
                return;
            }
            const link = el('a', {href: URL.createObjectURL(blob),
                download: (t.object + '_' + night.night + '_frame' +
                    (state.index + 1)).replace(/[^A-Za-z0-9_.-]+/g, '_') +
                    '.png'});
            link.click();
            setTimeout(() => URL.revokeObjectURL(link.href), 10000);
        }, 'image/png');
    });
    const labelsRow = el('div', {class: 'row'},
        el('span', {class: 'muted', text: 'Labels:'}),
        check('names', true, on => {
            state.shown.label = on;
            go(state.index);
        }),
        check('with V and motion', false, on => {
            state.shown.detail = on;
            go(state.index);
        }),
        el('label', {}, 'other known objects:', cutoff),
        save);
    const prev = el('button', {type: 'button', text: '◀',
        'aria-label': 'Previous frame'});
    const next = el('button', {type: 'button', text: '▶',
        'aria-label': 'Next frame'});
    prev.addEventListener('click', () => step(-1));
    next.addEventListener('click', () => step(1));

    const viewer = el('section', {class: 'viewer', 'aria-label': 'Frames'},
        stage,
        el('div', {class: 'caption'}, captionLeft, captionRight),
        el('div', {class: 'controls'},
            el('div', {class: 'row'}, play, prev, next, slider),
            el('div', {class: 'row'},
                range('Frames a second', 1, 10, 1, state.rate, v => {
                    state.rate = v;
                    if (state.playing) {
                        setPlaying(true);
                    }
                }),
                el('label', {}, 'Zoom', zoom), hold),
            el('div', {class: 'row'},
                range('Brightness', 0.4, 3, 0.05, 1, v => {
                    look.bright = v;
                    applyLook();
                }),
                range('Contrast', 0.4, 3, 0.05, 1, v => {
                    look.contrast = v;
                    applyLook();
                }),
                check('Invert', false, on => {
                    look.invert = on;
                    applyLook();
                })),
            marksRow, labelsRow),
        el('p', {class: 'hint', text: 'North is up and east is left, to ' +
            'the nearest quarter turn. A picture pixel is ' +
            scale.toFixed(2) + '″. Pictures are for looking, not for ' +
            'measuring. Space plays or pauses; ← and → step a frame; ' +
            'signed in, a accepts and x rejects the position shown.'}));

    // Sends a decision about the track or about 1 frame's position, and
    // shows it. `frame` is null for the track.
    const said = el('p', {class: 'said', role: 'status'});
    async function decide(frame, decision, note) {
        said.textContent = '';
        try {
            await send('/api/review', {kind: frame ? 'position' : 'track',
                id: frame ? frame.id : t.id, decision: decision,
                note: note || ''});
        } catch (failure) {
            said.textContent = failure.message;
            return;
        }
        const target = frame || t;
        target.decision = decision === 'clear' ? null : decision;
        target.decided_by = decision === 'clear' ? null : signedIn;
        target.decision_note = decision === 'clear' ? null : (note || '');
        if (frame) {
            drawDecisionCell(frames.indexOf(frame));
        } else {
            drawTrackDecision();
        }
    }
    // A small button that sends a decision.
    const decideButton = (text, label, kind, frame, decision, noteOf) => {
        const button = el('button', {type: 'button', class: 'small ' + kind,
            text: text, 'aria-label': label, title: label});
        button.addEventListener('click', event => {
            event.stopPropagation();
            decide(frame, decision, noteOf ? noteOf() : '');
        });
        return button;
    };
    // The cell of a position's row that shows its decision and, signed
    // in, the buttons to make one.
    const decisionCells = [];
    function drawDecisionCell(k) {
        const f = frames[k];
        const cell = decisionCells[k];
        if (!cell) {
            return;
        }
        cell.replaceChildren(decisionTag(f.decision));
        if (signedIn) {
            const n = k + 1;
            cell.append(' ',
                decideButton('✓', 'Accept position ' + n, 'yes', f, 'accept'),
                ' ',
                decideButton('✗', 'Reject position ' + n, 'no', f, 'reject'));
            if (f.decision) {
                cell.append(' ', decideButton('clear',
                    'Take back the decision about position ' + n, '', f,
                    'clear'));
            }
        }
    }
    // The panel for the decision about the whole track.
    const trackPanel = el('section', {class: 'decide',
        'aria-label': 'Decision about this object\'s night'});
    function drawTrackDecision() {
        const nodes = [el('strong', {text: 'This object\'s night: '}),
            decisionTag(t.decision)];
        if (t.decision) {
            nodes.push(el('span', {class: 'muted', text: ' by ' +
                (t.decided_by || '?') +
                (t.decision_note ? ': ' + t.decision_note : '')}));
        }
        if (signedIn) {
            const note = el('input', {type: 'text', maxlength: '2000',
                'aria-label': 'Note for the decision',
                placeholder: 'a note, if any'});
            const row = el('div', {class: 'row'}, note,
                decideButton('Accept the night',
                    'Accept this object\'s night, all its frames together',
                    'yes', null, 'accept', () => note.value),
                decideButton('Reject the night',
                    'Reject this object\'s night, all its frames together',
                    'no', null, 'reject', () => note.value));
            if (t.decision) {
                row.append(decideButton('Clear', 'Take the decision back',
                    '', null, 'clear'));
            }
            nodes.push(row);
            nodes.push(el('p', {class: 'hint', text: 'This decides the ' +
                'object\'s whole night. The ✓ and ✗ on a row of the ' +
                'table below decide that 1 position only; a rejected ' +
                'position is left out of an accepted night.'}));
        } else {
            nodes.push(el('p', {class: 'hint',
                text: 'Sign in, top right, to accept or reject.'}));
        }
        trackPanel.replaceChildren(...nodes, said);
    }

    const positions = table([
        {head: '#', num: true, cell: f => String(frames.indexOf(f) + 1)},
        {head: 'UTC', cell: f => clock(f.utc)},
        {head: 'Outcome', cell: f => f.outcome === 'found'
            ? tag('found', f.kept === 1 ? 'good' : 'warn')
            : tag(f.outcome || '–', 'bad')},
        {head: 'Kept', cell: f => f.kept === 1 ? 'yes' : 'no'},
        {head: 'Along ″', num: true, cell: f => signed(f.res_along, 2)},
        {head: 'Across ″', num: true, cell: f => signed(f.res_across, 2)},
        {head: '± RA ″', num: true, cell: f => fixed(f.sigma_ra, 2)},
        {head: '± Dec ″', num: true, cell: f => fixed(f.sigma_dec, 2)},
        {head: 'Mag', num: true, cell: f => fixed(f.mag, 2)},
        {head: 'Trail ″', num: true, cell: f => fixed(f.trail, 1)},
        // Last, and of a set width, so that a decision's words and
        // buttons appearing in it move no other column.
        {head: 'Decision', cell: () => el('span', {class: 'cell'})},
    ], frames, () => ({class: 'pick'}));
    positions.querySelectorAll('tbody tr').forEach((row, k) => {
        rows.push(row);
        row.addEventListener('click', () => step(k - state.index));
        decisionCells.push(row.querySelector('span.cell'));
        drawDecisionCell(k);
    });
    drawTrackDecision();
    const notShown = data.positions.length - frames.length;
    const side = el('section', {'aria-label': 'Decision and residuals'},
        trackPanel,
        el('h2', {text: 'Residuals, measured less predicted'}), plot);
    // The table has the page's full width, below the viewer: beside it,
    // in a narrow column, its later columns slid out of sight.
    const listed = el('section', {'aria-label': 'Positions'},
        el('h2', {text: 'Positions'}),
        notShown > 0 ? el('p', {class: 'notice', text: notShown +
            ' more of this object\'s rows belong to frames with no plate ' +
            'solution on record and are not shown.'}) : null,
        positions);
    show(...head, el('div', {class: 'review'}, viewer, side), listed);
    await load();
}

// ---- Reports --------------------------------------------------------------

// A report's state as a colored word: valid, not valid, or not checked
// against the schema.
function stateTag(state) {
    return tag(state, state === 'valid' ? 'good'
        : (state === 'not valid' ? 'bad' : 'warn'));
}

// Lock 1 of the 2 on the live endpoint, as a panel: whether this
// installation may send to the Minor Planet Center for real at all, who
// changed that last, and for a signed-in person the switch. Returns null
// when the server lists no such setting.
function liveLock(settings) {
    const live = settings.find(s => s.name === 'mpc.live_enabled');
    const lock = el('section', {class: 'decide',
        'aria-label': 'Live submission'});
    const drawLock = () => {
        const nodes2 = [el('strong', {text: 'Live submission: '}),
            live.on ? tag('enabled', 'warn') : tag('off', 'good'),
            el('p', {class: 'hint', text: live.on
                ? 'A report approved for the live endpoint can be sent ' +
                  'to the Minor Planet Center. Each report still needs ' +
                  'its own approval.'
                : 'Nothing can be sent to the Minor Planet Center\'s ' +
                  'live endpoint. Reports can still go to its test ' +
                  'endpoint.'})];
        if (live.changed) {
            nodes2.push(el('p', {class: 'hint',
                text: 'Last changed by ' + live.changed + ' UTC.'}));
        }
        if (signedIn) {
            const said2 = el('p', {class: 'said', role: 'status'});
            const flip = el('button', {type: 'button', text: live.on
                ? 'Turn live submission off' : 'Enable live submission'});
            flip.addEventListener('click', async () => {
                try {
                    const now = await send('/api/settings',
                        {name: live.name, on: !live.on});
                    live.on = now.on;
                    live.changed = signedIn + ' just now';
                    drawLock();
                } catch (failure) {
                    said2.textContent = failure.message;
                }
            });
            nodes2.push(el('div', {class: 'row'}, flip), said2);
        }
        lock.replaceChildren(...nodes2);
    };
    if (!live) {
        return null;
    }
    drawLock();
    return lock;
}

// Bytes in the unit that suits their size.
function bytesText(bytes) {
    if (bytes === null || bytes === undefined) {
        return '';
    }
    if (bytes >= 1e9) {
        return (bytes / 1e9).toFixed(2) + ' GB';
    }
    if (bytes >= 1e6) {
        return (bytes / 1e6).toFixed(1) + ' MB';
    }
    return bytes >= 1e3 ? (bytes / 1e3).toFixed(1) + ' kB' : bytes + ' B';
}

// Shows the settings and data page: the outside services and where each
// is changed, the lock on live submission, and every outside data set
// with what is on disk and, signed in, a fetch that states its size
// before it starts and its progress while it runs.
async function showSettings() {
    trail([]);
    const [settings, first] = await Promise.all([ask('/api/settings'),
        ask('/api/data').catch(() => null)]);
    const nodes = [el('h1', {text: 'Settings and data'}),
        el('p', {class: 'lede', text: 'Objectica reaches no outside ' +
            'service unless it is switched on, and fetches no file ' +
            'unless someone asks for it.'})];
    if (settings.services.length > 0) {
        nodes.push(el('h2', {text: 'Outside services'}), table([
            {head: 'Service', cell: s => s.title},
            {head: 'State', cell: s => s.state === 'on'
                ? tag('on', 'warn') : s.state},
            {head: 'Setting', cell: s => s.name},
            {head: 'Changed in', cell: s => s.where},
        ], settings.services), el('p', {class: 'hint', text: 'These are ' +
            'read when the server starts. A contact address is shown ' +
            'only as set or not set.'}));
    }
    const lock = liveLock(settings.settings);
    if (lock) {
        nodes.push(el('h2', {text: 'Sending to the Minor Planet Center'}),
            lock);
    }
    nodes.push(el('h2', {text: 'Outside data'}));
    if (!first) {
        nodes.push(el('p', {class: 'notice', text: 'This server was not ' +
            'given a data folder.'}));
        show(...nodes);
        return;
    }
    const folder = el('p', {class: 'hint'});
    const progress = el('p', {class: 'said', role: 'status'});
    const list = el('div', {});
    nodes.push(folder, progress, list);
    if (!signedIn) {
        nodes.push(el('p', {class: 'notice',
            text: 'Sign in, top right, to fetch a data set.'}));
    }
    let timer = null;
    leaveView = () => clearTimeout(timer);

    // What the fetch that is running, or the last one, has to say.
    function fetchText(fetch) {
        if (!fetch) {
            return '';
        }
        const done = fetch.results.map(r => r.file + ': ' + (r.ok
            ? (r.already ? 'already installed' : 'installed')
            : 'failed, ' + r.detail)).join('; ');
        if (!fetch.running) {
            return 'Last fetch (' + fetch.set + ', by ' + fetch.by + '): ' +
                done;
        }
        const part = fetch.total > 0
            ? Math.floor(100 * fetch.now / fetch.total) + '%, ' +
              bytesText(fetch.now) + ' of ' + bytesText(fetch.total)
            : 'starting';
        return 'Fetching ' + fetch.set + ', ' + (fetch.file || '') + ': ' +
            part + (done ? '. ' + done : '');
    }

    // Draws every set from an answer of /api/data, and asks again in a
    // second while a fetch runs.
    function draw(data) {
        folder.textContent = 'Data folder: ' + data.dir;
        progress.textContent = fetchText(data.fetch);
        const running = Boolean(data.fetch && data.fetch.running);
        list.replaceChildren(...data.sets.map(set => {
            const said = el('p', {class: 'said', role: 'status'});
            const row = el('div', {class: 'row'});
            if (signedIn) {
                const button = el('button', {type: 'button',
                    text: 'Fetch ' + set.id});
                button.disabled = running;
                button.addEventListener('click', () => sizeThenFetch(set,
                    row, said));
                row.append(button);
            }
            return el('section', {class: 'decide', 'aria-label': set.id},
                el('strong', {text: set.id + ': '}), set.title,
                el('p', {class: 'hint', text: set.source +
                    '. Worth fetching again: ' + set.refresh + '.'}),
                table([
                    {head: 'File', cell: f => f.name},
                    {head: 'State', cell: f => f.state === 'installed'
                        ? tag('installed', 'good')
                        : tag(f.state, f.state === 'missing' ? 'bad'
                            : 'warn')},
                    {head: 'Size', num: true, cell: f => f.state ===
                        'partial' ? bytesText(f.part_size) + ' arrived'
                        : bytesText(f.size)},
                    {head: 'Date (UTC)', cell: f => f.fetched
                        ? 'fetched ' + f.fetched
                        : (f.modified ? 'dated ' + f.modified : '')},
                ], set.files), row, said);
        }));
        clearTimeout(timer);
        if (running) {
            timer = setTimeout(async () => {
                try {
                    draw(await ask('/api/data'));
                } catch (failure) {
                    progress.textContent = failure.message;
                }
            }, 1000);
        }
    }

    // Asks the servers what a fetch of the set would bring, shows it, and
    // fetches only when that is confirmed.
    async function sizeThenFetch(set, row, said) {
        said.textContent = 'Asking for the size...';
        try {
            const sizes = await send('/api/data/' + set.id + '/size', {});
            const lines = sizes.files.map(f => f.name + ': ' +
                (f.size === null ? 'size not stated (' + f.error + ')'
                    : bytesText(f.size)) + ' from ' + f.url +
                (f.contact_sent ? ' (your contact address is sent to ' +
                    'this server)' : ''));
            said.textContent = lines.join('; ');
            const go = el('button', {type: 'button', class: 'main',
                text: 'Fetch now'});
            go.addEventListener('click', async () => {
                go.disabled = true;
                try {
                    await send('/api/data/' + set.id + '/fetch', {});
                    draw(await ask('/api/data'));
                } catch (failure) {
                    said.textContent = failure.message;
                }
            });
            row.replaceChildren(go);
        } catch (failure) {
            said.textContent = failure.message;
        }
    }

    show(...nodes);
    draw(first);
}

// Lists the reports built and, signed in, offers to build another from
// every night's accepted objects.
async function showReports() {
    trail([]);
    const data = await ask('/api/reports');
    const nodes = [el('h1', {text: 'Reports'}),
        el('p', {class: 'lede', text: 'A report is built from the objects ' +
            'whose night was accepted, less any position that was ' +
            'rejected, and is checked twice: against the Minor Planet ' +
            'Center\'s schema and against its rules. Nothing here is ' +
            'sent anywhere.'})];
    if (signedIn) {
        const application = el('input', {type: 'checkbox'});
        const said = el('p', {class: 'said', role: 'status'});
        const build = el('button', {type: 'button', class: 'main',
            text: 'Build a report'});
        build.addEventListener('click', async () => {
            said.textContent = '';
            build.disabled = true;
            try {
                const built = await send('/api/reports',
                    {application: application.checked});
                location.hash = '#/report/' + built.id;
            } catch (failure) {
                said.textContent = failure.message;
                build.disabled = false;
            }
        });
        nodes.push(el('section', {class: 'decide',
            'aria-label': 'Build a report'},
            el('div', {class: 'row'}, build,
                el('label', {}, application,
                    'as an observatory code application')),
            el('p', {class: 'hint', text: 'From every night on record, ' +
                'the objects whose night is accepted.'}), said));
    } else {
        nodes.push(el('p', {class: 'notice',
            text: 'Sign in, top right, to build a report.'}));
    }
    const lock = liveLock((await ask('/api/settings')).settings);
    if (lock) {
        nodes.push(lock);
    }
    if (data.reports.length === 0) {
        nodes.push(el('p', {class: 'muted', text: 'No report has been ' +
            'built yet.'}));
    } else {
        nodes.push(table([
            {head: 'Report', cell: r => el('a', {href: '#/report/' + r.id,
                text: 'Report ' + r.id})},
            {head: 'Built (UTC)', cell: r => r.built_at},
            {head: 'By', cell: r => r.built_by},
            {head: 'Kind', cell: r => r.kind === 'application'
                ? 'code application' : 'ordinary'},
            {head: 'State', cell: r => stateTag(r.state)},
            {head: 'Objects', num: true, cell: r => String(r.objects)},
            {head: 'Positions', num: true, cell: r => String(r.positions)},
            {head: 'Errors', num: true, cell: r => String(r.errors)},
            {head: 'Warnings', num: true, cell: r => String(r.warnings)},
        ], data.reports, r => ({class: 'pick',
            'data-go': '#/report/' + r.id})));
    }
    show(...nodes);
    view.querySelectorAll('tr.pick').forEach(row => {
        row.addEventListener('click', event => {
            if (!event.target.closest('a')) {
                location.hash = row.dataset.go;
            }
        });
    });
}

// Shows a report: its state, what each layer of checking found, what was
// left out, where a code application stands, its positions and its text.
async function showReport(id) {
    const data = await ask('/api/reports/' + id);
    const r = data.report;
    const c = data.checks || {};
    trail([['Report ' + r.id, null]]);
    const nodes = [
        el('h1', {}, 'Report ' + r.id + ' ', stateTag(r.state)),
        el('p', {class: 'lede', text: (r.kind === 'application'
            ? 'An observatory code application. ' : '') + 'Built ' +
            r.built_at + ' UTC by ' + r.built_by + ' with ' + r.program +
            '. Nothing has been sent.'}),
        facts([
            [String(r.objects), 'objects'],
            [String(r.positions), 'positions'],
            [String(r.errors), 'errors'],
            [String(r.warnings), 'warnings'],
            [String(c.rejected_left_out || 0), 'rejected positions left out'],
        ]),
    ];
    // Approval and sending: what stands in the way, what was approved,
    // what was sent and what came back, and the next step when signed in.
    const sending = data.sending || {approvals: [], submissions: []};
    nodes.push(el('h2', {text: 'Approval and sending'}));
    const sendPanel = el('section', {class: 'decide',
        'aria-label': 'Approval and sending'});
    const sendSaid = el('p', {class: 'said', role: 'status'});
    const approvedForTest = sending.approvals.some(a =>
        a.purpose === 'test' && a.sha256 === r.psv_sha256 && a.for_now);
    const approvedForLive = sending.approvals.some(a =>
        a.purpose === 'live' && a.sha256 === r.psv_sha256 && a.for_now);
    // Told by the server, which counts only sendings that went where
    // sendings go now: a rehearsal's do not stand for the MPC's.
    const receivedLive = sending.sent_live;
    if (sending.fault) {
        sendPanel.append(el('p', {}, tag('cannot be sent', 'bad'),
            ' ' + sending.fault + '.'));
    } else if (!signedIn) {
        sendPanel.append(el('p', {class: 'hint',
            text: 'Sign in, top right, to approve or send this report.'}));
    } else {
        const act = async (path, body, button) => {
            sendSaid.textContent = '';
            button.disabled = true;
            try {
                await send(path, body);
                route();
            } catch (failure) {
                sendSaid.textContent = failure.message;
                button.disabled = false;
            }
        };
        if (receivedLive) {
            sendPanel.append(el('p', {}, tag('sent', 'good'),
                ' The Minor Planet Center\'s live endpoint has received ' +
                'this report. It is not sent twice.'));
        } else if (sending.test_received && !sending.live_enabled) {
            sendPanel.append(el('p', {}, tag('test only', 'good'),
                ' The test endpoint has received this report. Live ' +
                'submission is off in this installation; it is turned on ' +
                'from the Reports page.'));
        } else if (sending.test_received && !approvedForLive) {
            const approve = el('button', {type: 'button', class: 'main',
                text: 'Approve for the LIVE endpoint'});
            approve.addEventListener('click', () => act('/api/reports/' +
                r.id + '/approve', {purpose: 'live'}, approve));
            sendPanel.append(el('div', {class: 'row'}, approve),
                el('p', {class: 'hint', text: 'The test endpoint has ' +
                    'received this report. This approval, recorded with ' +
                    'your name against this exact text, allows it to be ' +
                    'sent to the Minor Planet Center for real. It sends ' +
                    'nothing by itself.'}));
        } else if (sending.test_received && approvedForLive) {
            // A deliberate step: the button works only once the box
            // beside it has been ticked.
            const meant = el('input', {type: 'checkbox'});
            const post = el('button', {type: 'button', class: 'main',
                disabled: true, text: 'Send to the Minor Planet Center'});
            meant.addEventListener('change', () => {
                post.disabled = !meant.checked;
            });
            post.addEventListener('click', () => act('/api/reports/' +
                r.id + '/submit', {endpoint: 'live'}, post));
            sendPanel.append(el('p', {}, tag('live', 'warn'),
                ' This sends the report to the Minor Planet Center for ' +
                'real, with the contact address set for this server. It ' +
                'cannot be taken back.'),
                el('div', {class: 'row'},
                    el('label', {}, meant, 'I mean to send report ' + r.id +
                        ' to the Minor Planet Center'), post));
        } else if (!approvedForTest) {
            const approve = el('button', {type: 'button', class: 'main',
                text: 'Approve for the test endpoint'});
            approve.addEventListener('click', () => act('/api/reports/' +
                r.id + '/approve', {purpose: 'test'}, approve));
            sendPanel.append(el('div', {class: 'row'}, approve),
                el('p', {class: 'hint', text: 'Your approval is recorded ' +
                    'with your name against this exact text (the SHA-256 ' +
                    'below). It sends nothing.'}));
        } else {
            const post = el('button', {type: 'button', class: 'main',
                text: 'Send to the MPC\'s test endpoint'});
            post.addEventListener('click', () => act('/api/reports/' +
                r.id + '/submit', {endpoint: 'test'}, post));
            sendPanel.append(el('div', {class: 'row'}, post),
                el('p', {class: 'hint', text: 'This posts the report, and ' +
                    'the contact address set for this server, to the ' +
                    'Minor Planet Center\'s test endpoint, which the MPC ' +
                    'provides for trying a submission out.'}));
        }
    }
    sendPanel.append(sendSaid);
    nodes.push(sendPanel);
    if (sending.approvals.length > 0) {
        nodes.push(table([
            {head: 'Approved for', cell: a => (a.purpose === 'test'
                ? 'the test endpoint' : 'the live endpoint') +
                (a.stand_in ? ' (a stand-in, not the MPC)' : '')},
            {head: 'By', cell: a => a.user},
            {head: 'At (UTC)', cell: a => a.at},
            {head: 'Of this text', cell: a => a.sha256 === r.psv_sha256
                ? tag('yes', 'good') : tag('no', 'bad')},
            {head: 'Counts now', cell: a => a.for_now
                ? tag('yes', 'good') : tag('no, given for another address',
                    'warn')},
        ], sending.approvals));
    }
    if (sending.submissions.length > 0) {
        nodes.push(table([
            {head: 'Sent to', cell: s => (s.endpoint === 'test'
                ? 'the test endpoint' : 'the live endpoint') +
                (s.stand_in ? ' (a stand-in, not the MPC)' : '')},
            {head: 'By', cell: s => s.user},
            {head: 'At (UTC)', cell: s => s.at},
            {head: 'Outcome', cell: s => s.received
                ? tag('received', 'good') : tag('not received', 'bad')},
            {head: 'Status', num: true, cell: s => String(s.status)},
            {head: 'MPC submission ID', cell: s => s.mpc_id || '–'},
            {head: 'What came back', wrap: true,
                cell: s => s.received ? s.answer : (s.error || s.answer)},
            {head: 'What the MPC says of it', wrap: true, cell: s => {
                // Only a live submission that was received can be asked
                // about; the MPC keeps no status for the test endpoint's.
                if (s.endpoint !== 'live' || !s.received || !s.mpc_id) {
                    return '–';
                }
                const cell = el('span', {});
                const st = s.status_asked;
                if (st) {
                    const verdict = st.http_status === 404
                        ? tag('not known to the MPC', 'warn')
                        : (st.accepted === true ? tag('accepted', 'good')
                            : (st.accepted === false
                                ? tag('not accepted', 'bad')
                                : tag('no answer', 'warn')));
                    cell.append(verdict, ' asked ' + st.at + ' UTC');
                    for (const fault of st.faults || []) {
                        cell.append(el('div', {class: 'muted',
                            text: fault.message || JSON.stringify(fault)}));
                    }
                }
                if (signedIn) {
                    const asking = el('button', {type: 'button',
                        class: 'small', text: 'Ask the MPC'});
                    asking.addEventListener('click', async () => {
                        asking.disabled = true;
                        try {
                            await send('/api/submissions/' + s.id +
                                '/status');
                            route();
                        } catch (failure) {
                            sendSaid.textContent = failure.message;
                            asking.disabled = false;
                        }
                    });
                    cell.append(' ', asking);
                }
                return cell;
            }},
        ], sending.submissions));
        nodes.push(el('p', {class: 'hint', text: 'A submission ID is a ' +
            'receipt, not a verdict: the MPC gives one even to text that ' +
            'is no report.'}));
    }

    nodes.push(el('h2', {text: 'The 2 layers of checking'}));
    const checks = el('ul', {class: 'plain'});
    if (!c.schema_checked) {
        checks.append(el('li', {}, tag('not checked', 'warn'),
            ' The Minor Planet Center\'s schema was not at hand, so the ' +
            'report cannot be called valid. "objectica data fetch ades" ' +
            'brings it.'));
    } else if ((c.schema_errors || []).length === 0) {
        checks.append(el('li', {}, tag('passed', 'good'),
            ' The Minor Planet Center\'s schema.'));
    } else {
        checks.append(el('li', {}, tag('refused', 'bad'),
            ' The Minor Planet Center\'s schema:'));
        for (const line of c.schema_errors) {
            checks.append(el('li', {text: line}));
        }
    }
    const findings = c.findings || [];
    if (findings.length === 0) {
        checks.append(el('li', {}, tag('passed', 'good'),
            ' The Minor Planet Center\'s other rules' +
            (r.kind === 'application' ? ' and the application\'s' : '') +
            ', against its lists of ' + (c.lists_of || '?') + '.'));
    }
    for (const f of findings) {
        checks.append(el('li', {}, tag(f.error ? 'error' : 'warning',
            f.error ? 'bad' : 'warn'), ' ' + f.text));
    }
    nodes.push(checks);
    if ((c.notes || []).length > 0) {
        nodes.push(el('h2', {text: 'What was left out'}));
        const notes = el('ul', {class: 'plain'});
        for (const note of c.notes) {
            notes.append(el('li', {text: note}));
        }
        nodes.push(notes);
    }
    if ((c.progress || []).length > 0) {
        nodes.push(el('h2', {text: 'Where the application stands'}));
        const qualifying = c.progress.filter(o => o.qualifies).length;
        nodes.push(el('p', {class: 'lede', text: qualifying +
            ' of the 10 objects an application needs qualify.'}));
        nodes.push(table([
            {head: 'Object', cell: o => o.object},
            {head: 'Numbered', cell: o => o.numbered ? 'yes' : 'no'},
            {head: 'Near-Earth', cell: o => o.near_earth ? 'yes' : 'no'},
            {head: 'V', num: true, cell: o => fixed(o.predicted_v, 1)},
            {head: 'Positions by night',
                cell: o => (o.positions || []).join(', ')},
            {head: 'Standing', cell: o => o.qualifies
                ? tag('qualifies', 'good') : (o.needs_a_night
                    ? tag('needs a second night', 'warn')
                    : tag('does not qualify', 'bad'))},
        ], c.progress));
    }
    nodes.push(el('h2', {text: 'Positions'}));
    nodes.push(table([
        {head: 'Object', cell: p => p.object},
        {head: 'UTC', cell: p => p.utc},
        {head: 'Night', cell: p => p.night},
        {head: 'Frame', cell: p => p.frame},
        {head: 'Still on record', cell: p => p.known_position_id === null
            ? tag('no', 'warn') : 'yes'},
    ], data.positions));
    nodes.push(el('h2', {text: 'The report as PSV'}));
    if (data.psv === null) {
        nodes.push(el('p', {class: 'notice bad', text: 'The file is gone ' +
            'or is no longer the file that was recorded.'}));
    } else {
        nodes.push(el('p', {class: 'hint'}, 'SHA-256 ',
            el('span', {class: 'sum', text: r.psv_sha256})));
        nodes.push(el('pre', {class: 'text', tabindex: '0',
            'aria-label': 'The report as PSV', text: data.psv}));
    }
    show(...nodes);
}

// ---- Which view -----------------------------------------------------------

// Shows the view the address names, or says what went wrong.
async function route() {
    if (leaveView) {
        leaveView();
        leaveView = null;
    }
    const parts = location.hash.replace(/^#\/?/, '').split('/');
    try {
        if (parts[0] === 'night' && /^\d+$/.test(parts[1] || '')) {
            await showNight(parts[1]);
        } else if (parts[0] === 'track' && /^\d+$/.test(parts[1] || '')) {
            await showTrack(parts[1]);
        } else if (parts[0] === 'report' && /^\d+$/.test(parts[1] || '')) {
            await showReport(parts[1]);
        } else if (parts[0] === 'reports') {
            await showReports();
        } else if (parts[0] === 'settings') {
            await showSettings();
        } else {
            await showNights();
        }
    } catch (failure) {
        trail([]);
        // From another machine every page needs a signed-in user.
        if (failure.status === 401 && !signedIn) {
            show(el('h1', {text: 'Sign in to continue'}),
                el('p', {text: 'This server is being reached from another '
                    + 'machine, so every page needs a signed-in user. Use '
                    + 'the form at the top right.'}));
            return;
        }
        show(el('h1', {text: 'That could not be shown'}),
            el('p', {class: 'notice bad', text: failure.message}),
            el('p', {}, el('a', {href: '#/', text: 'Back to the nights'})));
    }
}

// Puts the program's version in the footer. From another machine it is
// answered only once signed in, so it is asked again then.
function showVersion() {
    ask('/api/health').then(health => {
        document.getElementById('version').textContent = health.program;
    }).catch(() => {});
}

window.addEventListener('hashchange', route);
showVersion();
// Who is signed in is asked once, before the first view is shown.
ask('/api/session').then(session => {
    signedIn = session.user;
}).catch(() => {
    signedIn = null;
}).finally(() => {
    drawAccount();
    route();
});
