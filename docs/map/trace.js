// A mathematical trace of one pair, not a reconstruction of kernel timing.
// The sample strings are ASCII, so an index here is also a solver byte index.
const bit = i => 1n << BigInt(i);
const count = mask => mask.toString(2).split('1').length - 1;
const esc = s => String(s).replaceAll('&', '&amp;').replaceAll('<', '&lt;').replaceAll('>', '&gt;');
const indices = n => Array.from({length: n}, (_, i) => i);

function windowStart(n, focus) {
  return Math.max(0, Math.min(n - 8, focus - 3));
}

// Column::edge and Column::advance on a single conceptual register. A BigInt
// lets the carry propagate through all pattern rows without modeling padding,
// clipped sections, lane delays or seams. Retain only the displayed columns.
function scan(pattern, text, stops, blockRows, panelEnd) {
  const m = pattern.length, live = bit(m) - 1n;
  const masks = new Map(), columns = [];
  for (let i = 0; i < m; ++i) {
    const c = pattern[i];
    masks.set(c, (masks.get(c) || 0n) | bit(i));
  }
  let up = live, down = 0n, score = m, last = 0;
  for (let j = 1; j <= text.length; ++j) {
    const byte = text[j - 1], match = masks.get(byte) || 0n;
    const sum = (match & up) + up;
    const nonpositive = (up | match | sum) & ~down;
    const negative = up & (match | ~sum);
    const free = match | down, above = nonpositive << 1n;
    up = (((negative << 1n) & free) | (above & ~free)) & live;
    down = free & ~above;
    const before = score;
    score += 1 - Number(!!(nonpositive & bit(m - 1))) - Number(!!(negative & bit(m - 1)));
    if (!stops.has(j)) continue;

    const probe = panelEnd && j === text.length - m + panelEnd;
    const start = windowStart(m, probe ? panelEnd - 1 : Math.floor((j - 1) * m / text.length));
    const bits = indices(Math.min(m, 8)).map(i => bit(start + i));
    const edge = bit(blockRows - 1);
    columns.push({
      j, byte, start, before, score, skipped: j - last - 1,
      hits: bits.map(b => !!(match & b)), matches: count(match),
      changes: bits.map(b => Number(!!(up & b)) - Number(!!(down & b))),
      rises: count(up), falls: count(down),
      carry: Number(!!(nonpositive & edge)) + 2 * Number(!!(negative & edge)),
      // A linked warp's first probe aligns the two remaining suffixes.
      seam: panelEnd ? j + count(up & (bit(panelEnd) - 1n)) - count(down & (bit(panelEnd) - 1n)) : null,
    });
    last = j;
  }
  return columns;
}

// Reconstruct one edit script only for a small pair that fits on the board.
// The solver returns the distance, not the script or this prefix matrix.
function align(a, b) {
  const d = indices(a.length + 1).map(i => indices(b.length + 1).map(j => i + j));
  for (let i = 1; i <= a.length; i++) for (let j = 1; j <= b.length; j++)
    d[i][j] = Math.min(d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + (a[i - 1] !== b[j - 1]));
  const pairs = [];
  let i = a.length, j = b.length;
  while (i || j) {
    const diagonal = i && j && d[i][j] === d[i - 1][j - 1] + (a[i - 1] !== b[j - 1]);
    const remove = !diagonal && i && d[i][j] === d[i - 1][j] + 1;
    pairs.push({a: diagonal || remove ? a[i - 1] : '', b: remove ? '' : b[j - 1], j});
    if (diagonal || remove) i--;
    if (!remove) j--;
  }
  return pairs.reverse();
}

export function lesson(path) {
  const {kind, target, steps, capture, record, ordinal, sample: {pattern, text}} = path;
  const run = kind === 'run', bypass = run || kind === 'disjoint';
  const m = pattern.length, n = text.length;
  const frames = [];
  const has = id => steps.some(s => s.id === id);
  const add = (id, title, detail, data = {}) => {
    if (has(id)) frames.push({id, title, detail, duration: data.byte ? 1800 : 2800, j: 0, ...data});
  };
  const roles = run ? 'The first word is a run of “' + pattern[0] + '”. Count that byte in its partner.'
    : bypass ? 'Test these bytes against the whole pattern group’s range.'
    : 'Word ' + record.pattern + ' supplies ' + m + ' pattern rows. Word ' + record.text + ' supplies ' + n + ' text columns.';
  for (const step of steps) {
    if ('PJL'.includes(step.id[0])) {
      let detail = step.id === 'P1' ? roles : step.value;
      if (step.id === 'J2')
        detail = 'Recorded launch: ' + capture.blocks + (capture.blocks === 1 ? ' block' : ' blocks') +
          ' × ' + capture.threads + (capture.threads === 1 ? ' thread.' : ' threads.');
      if (step.id === 'J3')
        detail = target.gpu ? 'Recorded writer: lane ' + record.lane + ' in block ' + record.worker + '.'
          : 'Recorded assignment: worker ' + record.worker + ' handled tile ' + record.job + '.';
      add(step.id, step.title, detail);
    }
    if (step.id === 'U1') {
      if (record.hit) add(step.id, 'Reuse the match masks', 'Recorded cache hit: the worker already had the table for this group.');
      else add(step.id, step.title, bypass ? 'Build the table for the whole pattern group before testing this particular text.'
        : step.value + '. Store one bit for each matching pattern row before reading the text.');
    }
  }

  let total;
  if (bypass) {
    const matches = run ? [...text].filter(c => c === pattern[0]).length : 0;
    const kept = Math.min(m, matches);
    total = Math.max(m, n) - kept;
    add('R1', run ? 'Count the usable matches' : 'No match is possible',
      run ? '“' + pattern[0] + '” occurs ' + matches + ' times. At most ' + m + ' can be kept.'
          : 'No text byte lies in the group’s byte range. Substitute the overlap, then change the length.',
      {formula: Math.max(m, n) + ' − ' + kept + ' = ' + total});
  } else {
    const {sections: [first, next], split, bits: blockRows, schedule: {delay}} = record;
    const panel = kind === 'panel', panelEnd = panel ? first[1] : 0;
    const probe = panel ? n - m + panelEnd : first[3];
    const middle = has('U4') || panel ? probe : Math.ceil(n / 2);
    const stops = new Set(n <= 8 ? indices(n).map(i => i + 1) : [1, 2, middle, n - 1, n]);
    const columns = scan(pattern, text, stops, blockRows, panelEnd);
    for (const c of columns) {
      const current = '“' + c.byte + '” · ' + c.j + ' / ' + n;
      const lookup = split ? 'Intersect the two half-byte masks.' : 'Look up the prebuilt byte mask.';
      add('U1', 'Read ' + current, lookup + ' ' + c.matches + ' matching ' + (c.matches === 1 ? 'row.' : 'rows.'),
        {...c, compare: true});
      add('U2', 'Advance column ' + c.j, 'Distance to the first ' + c.j + ' text ' +
        (c.j === 1 ? 'byte' : 'bytes') + ': ' + c.before + ' → ' + c.score + '.', c);
      if (c.j === 1) {
        const lag = delay + (delay === 1 ? ' tick' : ' ticks') + ' later.';
        const transfer = split ? 'The next warp lane consumes it ' + lag
          : 'The next block consumes it in the same lane.';
        const delta = ['+1', '0', null, '−1'][c.carry];
        add('U3', 'Pass the bottom edge', kind === 'staged'
          ? 'The last block in stage one sends two bits to stage two in the same vector. They arrive ' + lag
          : 'At row ' + blockRows + ' the horizontal change is ' + delta + '. ' + transfer,
          kind === 'staged' ? c : {...c, formula: delta + ' → ' + c.carry.toString(2).padStart(2, '0')});
      }
      if (c.j === probe && panel) {
        add('U5', 'Preserve the seam', 'The first panel ends at row ' + panelEnd + '. Encode each horizontal change (+1, 0, −1) as 0, 1, 3 for the next panel.', c);
        add('U4', 'Bound the remaining work',
          'At row ' + panelEnd + ' and column ' + probe + ', the remaining lengths agree. ' +
          'Recorded next panel: text [' + next[2] + ', ' + next[3] + '), cap ' + next[6] + '.',
          {...c, formula: c.seam + ' + ' + (m - panelEnd) + ' = ' + (c.seam + m - panelEnd)});
      } else if (c.j === probe && has('U4')) {
        add('U4', 'Check the live interval',
          'Recorded first cut: text [' + first[2] + ', ' + first[3] + ') used rows [' + first[0] + ', ' +
            Math.min(first[1], m) + ') at cost cap ' + first[6] + '. The bound must be safe for every lane.', c);
      }
    }
    const last = columns.at(-1);
    total = last.score;
    add('R1', 'Reconstruct the distance', 'Start at the text length. Add every rise down the last column and subtract every fall.',
      {...last, byte: null, formula: n + ' + ' + last.rises + ' − ' + last.falls + ' = ' + total});
  }
  add('R2', 'Write ' + total + ' to the triangle',
    'Original word indices ' + Math.min(record.text, record.pattern) + ' and ' + Math.max(record.text, record.pattern) +
      ' identify slot ' + ordinal + ', regardless of sorting or scan direction.',
    {j: n, formula: 'Recorded: out[' + ordinal + '] = ' + record.distance});
  return {pattern, text, total, frames, bypass, run, aligned: Math.max(m, n) <= 8 ? align(pattern, text) : null};
}

function letters(word, start, cursor = -1, match = '') {
  return (start ? '…' : '') + [...word.slice(start, start + 8)].map((c, i) =>
    '<b class="' + (i + start === cursor ? 'reading' : c === match ? 'tr-hit' : '') + '">' + esc(c) + '</b>'
  ).join('') + (start + 8 < word.length ? '…' : '');
}

function rows(trace, frame) {
  const {pattern, text, run} = trace;
  const j = frame.j - 1, match = run ? pattern[0] : '';
  return '<span class="tr-pair"><span>' + letters(pattern, frame.start ?? 0, -1, frame.byte) +
    '</span><span>' + letters(text, windowStart(text.length, j), frame.byte ? j : -1, match) + '</span></span>';
}

function alignment(trace, f) {
  return '<span class="tr-align">' + trace.aligned.map(({a,b,j}) =>
    '<span class="' + (a !== b ? 'tr-edit' : '') + '"><b class="' + (a === f.byte ? 'tr-hit' : '') +
    '">' + esc(a || '·') + '</b><i></i><b class="' + (b && f.byte && j === f.j ? 'reading' : '') +
    '">' + esc(b || '·') + '</b></span>').join('') + '</span>';
}

export function strip(trace, step = 0) {
  const f = typeof step === 'number' ? trace.frames[step] : step;
  return (trace.aligned ? alignment(trace, f) : rows(trace, f)) +
    '<span class="tr-result"><b>' + trace.total + '</b> ' + (trace.total === 1 ? 'edit' : 'edits') + '</span>';
}

export function framePanel(trace, step = 0) {
  const f = typeof step === 'number' ? trace.frames[step] : step;
  const {pattern, text} = trace;
  let view, note;
  if (f.hits && f.id !== 'R1') {
    const line = (label, values) => '<span>' + label + '</span>' + values.map((v, i) =>
      '<b class="' + (f.hits[i] ? 'tr-hit' : '') + '">' + esc(v) + '</b>').join('');
    view = '<div class="tr-word"><span>Text</span>' + letters(text, windowStart(text.length, f.j - 1), f.j - 1) + '</div>' +
      '<div class="tr-bits" style="--cells:' + f.hits.length + '">' +
      line('Row', [...pattern.slice(f.start, f.start + 8)]) + line('Match', f.hits.map(Number)) +
      (f.compare ? '' : line('Change', f.changes.map(v => ['−1','0','+1'][v + 1]))) + '</div>';
    const portion = pattern.length > f.hits.length ? 'Rows ' + (f.start + 1) + '–' + (f.start + f.hits.length) + ' of ' + pattern.length + '. ' : '';
    note = 'Full-grid replay · ' + portion + (f.compare ? 'A 1 marks a row equal to the highlighted byte.' :
      'Changes are relative to the row above. These bits are calculated, not recorded.');
    if (f.compare && f.skipped) note += ' Skipped ' + f.skipped + ' columns in this view.';
  } else if (trace.aligned && f.id === 'R2') {
    view = alignment(trace, f);
    note = 'One reconstructed alignment. A dot marks a gap.';
  } else {
    view = rows(trace, f);
    note = (trace.bypass ? 'Two words' : 'Pattern · text') + ' / ' + pattern.length + ' · ' + text.length + ' bytes';
    if (trace.bypass) note += ' · no sweep';
    if (f.id === 'R1') note += ' · calculated independently';
  }
  return '<section class="tr-frame"><h3>' + esc(f.title) + '</h3><p>' + esc(f.detail) + '</p>' +
    '<div class="tr-sample">' + view + (f.formula ? '<strong>' + esc(f.formula) + '</strong>' : '') +
    '</div><small>' + esc(note) + '</small></section>';
}
