// Small, deterministic teaching examples. A step is not a processor cycle or a timing.
const ink = '#18263b', muted = '#596b84', edge = '#dce4ef', accent = 'var(--accent)', tint = 'var(--tint)';
const range = n => Array.from({length: n}, (_, i) => i);
const label = (x, y, value, color = ink, size = 17, anchor = 'start', weight = 550) =>
  `<text x="${x}" y="${y}" text-anchor="${anchor}" font-size="${size}" font-weight="${weight}" fill="${color}">${value}</text>`;
const box = (x, y, w, h, fill = 'white', stroke = edge, r = 6) =>
  `<rect x="${x}" y="${y}" width="${w}" height="${h}" rx="${r}" fill="${fill}" stroke="${stroke}"/>`;
const ball = (x, y, r = 7) =>
  `<circle cx="${x}" cy="${y}" r="${r}" fill="${accent}"/><circle cx="${x - r / 3}" cy="${y - r / 3}" r="${r / 4}" fill="white" opacity=".65"/>`;

function shortcut(run) {
  const pattern = run ? 'aaa' : 'abc', text = run ? 'banana' : 'wxyz';
  return {
    title: run ? 'Count the usable matches' : 'Check for a common byte',
    caption: run ? 'Each highlighted a can match one a in the run. Even more matches could not save more than three edits.'
      : 'With disjoint alphabets, substitute three bytes and insert one. The longer length gives the distance.',
    max: text.length, initial: text.length,
    draw(t) {
      const match = c => pattern.includes(c);
      const hits = [...text.slice(0, t)].filter(match).length;
      const row = (word, y, marked) => [...word].map((c, i) => {
        const x = 119 + 47 * i, on = marked(i);
        return box(x, y, 40, 42, on ? tint : 'white', on ? accent : edge)
          + label(x + 20, y + 28, c, on ? accent : ink, 23, 'middle', 650);
      }).join('');
      return label(18, 68, 'Pattern', muted) + row(pattern, 40, i => i < hits)
        + label(18, 157, 'Text', muted) + row(text, 129, i => i < t && match(text[i]))
        + ball(92 + t * 47, 108)
        + box(444, 22, 216, 182, 'white', edge, 12)
        + label(465, 57, run ? 'Usable hits' : 'Shared bytes', muted)
        + label(465, 98, `${hits}`, accent, 32, 'start', 700)
        + label(465, 140, 'Distance', muted)
        + label(465, 177, t === text.length ? `${text.length} − ${hits} = ${text.length - hits}` : 'Not final', ink, 25);
    },
  };
}

function orientation(gpu, packed) {
  const limit = packed ? Infinity : gpu ? 1024 : 512;
  const partners = [21, 52, 62, 71, 146, 234];
  return {
    title: 'Same pair, two orientations',
    caption: packed ? 'Step through partners of a 750-byte word. The CPU picks the shorter pattern through 64 bytes; the fast GPU path keeps 750.'
      : `A2 uses the left layout here. A ${limit}-row ${gpu ? 'GPU' : 'CPU'} panel ${gpu ? 'holds all 750 rows.' : 'leaves 238 rows for another pass.'}`,
    max: packed ? partners.length - 1 : 10, initial: packed ? 1 : 6,
    draw(t) {
      const short = packed ? partners[t] : 234;
      return [750, short].map((rows, i) => {
        const cols = i ? 750 : short, w = cols / 5, h = rows / 5;
        const x = i ? 371 : 47, y = 110 - h / 2;
        const selected = rows === (gpu || short > 64 ? 750 : short);
        const extent = packed ? (selected ? w : 0) : w * t / 10;
        const note = packed ? (selected ? (gpu ? 'GPU choice' : 'CPU choice') : 'Alternative')
          : rows > limit ? 'Two passes' : 'One pass';
        return box(x, y, w, h) + box(x, y, extent, h, tint, accent)
          + (rows > limit ? `<path d="M${x} ${y + limit / 5}h${w}" stroke="${ink}" stroke-width="2" stroke-dasharray="4 2"/>` : '')
          + (packed && !selected ? '' : ball(x + extent, y + h / 2))
          + label(x + w + 20, 91, `${rows} rows`, ink, 18)
          + label(x + w + 20, 118, `${cols} columns`, muted)
          + label(x + w + 20, 150, note, packed && !selected ? muted : accent, 18);
      }).join('');
    },
  };
}

// The nine longest words each own the next four partners, including across the wrap.
function circle() {
  const point = i => [154 + 90 * Math.sin(i * 2 * Math.PI / 9), 114 - 90 * Math.cos(i * 2 * Math.PI / 9)];
  return {
    title: 'Nine equal-length texts share 36 pairs',
    caption: 'Start at the solid circle and take the next four words clockwise. Every pair belongs to just one text.',
    max: 8, initial: 6,
    draw(t) {
      const partners = [1, 2, 3, 4].map(d => (t + d) % 9);
      const [x, y] = point(t);
      return `<circle cx="154" cy="114" r="90" fill="none" stroke="${edge}" stroke-width="2"/>`
        + partners.map(j => `<path d="M${x},${y} L${point(j)}" stroke="${accent}" stroke-width="2" opacity=".65"/>`).join('')
        + range(9).map(i => {
          const [a, b] = point(i), active = partners.includes(i);
          return `<circle cx="${a}" cy="${b}" r="17" stroke="${i === t || active ? accent : edge}" fill="${i === t ? accent : active ? tint : 'white'}"/>`
            + label(a, b + 6, i, i === t ? 'white' : ink, 17, 'middle', 650);
        }).join('')
        + label(327, 58, `Text ${t}`, ink, 25, 'start', 700)
        + label(327, 91, 'Partner patterns', muted)
        + partners.map((j, k) => box(327 + k * 65, 110, 53, 42, tint, accent)
          + label(353 + k * 65, 138, j, accent, 20, 'middle', 650)).join('')
        + label(327, 192, '9 owners × 4 pairs = 36', ink, 18);
    },
  };
}

// Change only the worker count. These are queue slots from the scheduling rules,
// not measured times or a prediction of which core will claim each slot.
function packing(split) {
  const lengths = [258, 255, 234, 146, 97, 73, 71];
  return {
    title: split ? 'One job or two per long text?' : 'How much text fits in a job?',
    caption: split ? 'Step through 1–16 workers. Above eight, each of the 16 long texts gets a second slot for short patterns.'
      : 'Step through 1–16 workers. The seven medium texts scan a full pack of tall patterns. Each bracket is a job.',
    max: 15, initial: 9,
    draw(t) {
      const workers = t + 1, budget = workers === 1 ? Infinity : workers <= 8 ? 640 : 384;
      const header = label(26, 42, `${workers} worker${workers === 1 ? '' : 's'}`, accent, 23, 'start', 650);
      if (split) {
        const separate = 2 * workers > 16;
        return header + label(654, 42, separate ? '32 slots' : '16 slots', ink, 21, 'end')
          + label(26, 105, 'Long scans', muted) + label(26, 158, 'Short scans', muted)
          + range(16).map(i => box(158 + 31 * i, 78, 25, separate ? 40 : 93, tint, accent)
            + (separate ? box(158 + 31 * i, 131, 25, 40, tint, accent) : '')).join('')
          + label(399, 206, separate ? 'Two claims per text' : 'One claim per text', muted, 17, 'middle');
      }
      const groups = [];
      lengths.forEach((bytes, i) => {
        if (!groups.length || groups.at(-1).bytes + bytes > budget) groups.push({start: i, bytes: 0});
        groups.at(-1).bytes += bytes;
      });
      return header + label(654, 42, `${budget === Infinity ? 'No cap' : budget + '-byte cap'} · ${groups.length} job${groups.length === 1 ? '' : 's'}`, ink, 20, 'end')
        + lengths.map((n, i) => box(26 + 91 * i, 78, 82, 44, tint, edge)
          + label(67 + 91 * i, 106, n, ink, 18, 'middle')).join('')
        + groups.map(({start, bytes}, i) => {
          const x = 26 + 91 * start, w = ((groups[i + 1]?.start ?? lengths.length) - start) * 91 - 9;
          return `<path d="M${x},139 v12 h${w} v-12" fill="none" stroke="${accent}" stroke-width="2"/>`
            + label(x + w / 2, 184, `${bytes} B`, accent, 18, 'middle', 650);
        }).join('');
    },
  };
}

// A2's pair rank runs down columns. Output slots instead run along rows, in original input order.
function triangle(output, gpu, route) {
  const pairs = range(9).flatMap(j => range(j).map(i => [i, j]));
  const original = [4, 0, 6, 1, 7, 5, 8, 2, 3];
  return {
    title: output ? 'Restore the original pair order' : 'The first 36 pairs',
    caption: output ? 'Example: nine reordered words. Each ball lands directly in the output slot for the two original indices.'
      : 'The nine 750-byte words account for 36 large squares. Each step highlights one pair, not a whole batch.',
    max: 35, initial: 17,
    draw(t) {
      const [a, b] = pairs[t];
      const [i, j] = output ? [original[a], original[b]].sort((x, y) => x - y) : [a, b];
      const slot = i * (17 - i) / 2 + j - i - 1;
      const x = col => 61 + col * 27, y = row => 42 + row * 23;
      return range(8).map(k => label(x(k + 1), 19, k + 1, muted, 16, 'middle')
          + label(44, y(k) + 6, k, muted, 16, 'middle')).join('')
        + pairs.map(([r, c]) => box(x(c) - 11, y(r) - 10, 22, 20, i === r || j === c ? tint : 'white', edge, 4)).join('')
        + ball(x(j), y(i), 8)
        + label(351, 53, output ? 'Reordered indices' : gpu && route === 'a2' ? 'Block / pair rank' : 'Pair rank', muted)
        + label(351, 92, output ? `(${a}, ${b})` : t, accent, 30, 'start', 700)
        + label(351, 139, output ? 'Original indices' : 'Length-sorted indices', muted)
        + label(351, 177, `(${i}, ${j})${output ? '   ·   slot ' + slot : ''}`, ink, 23);
    },
  };
}

function shortLane() {
  const lengths = [19, 16, 13, 10];
  return {
    title: 'Pack four patterns into 64 bits',
    caption: 'Each colored bit holds a pattern row. Leave two blank guards between neighbors so a carry cannot reach the next pattern.',
    max: lengths.length, initial: 3,
    draw(t) {
      const live = lengths.slice(0, t).reduce((sum, n) => sum + n, 0);
      const guards = 2 * Math.max(0, t - 1), used = live + guards;
      const x = bit => 20 + bit * 10;
      let start = 0;
      const bits = range(64).map(i => box(x(i), 96, 8, 46, i < used ? ink : 'white', i < used ? ink : edge, 2));
      const patterns = lengths.map((n, k) => {
        const name = 'ABCD'[k], center = 100 + k * 160;
        const chip = box(center - 69, 10, 138, 36, k < t ? tint : 'white', k < t ? accent : edge)
          + label(center, 34, `${name} · ${n} rows`, k < t ? accent : muted, 17, 'middle');
        if (k >= t) return chip;
        const middle = x(start + n / 2);
        for (let i = start; i < start + n; ++i) bits[i] = box(x(i), 96, 8, 46, accent, accent, 2);
        start += n + 2;
        return chip + label(middle, 82, name, accent, 17, 'middle', 700);
      }).join('');
      return patterns + bits.join('') + label(20, 82, '0', muted) + label(660, 82, '63', muted, 17, 'end')
        + [[accent, live, 'pattern'], [ink, guards, 'guard'], ['white', 64 - used, 'free']].map(([color, count, kind], i) =>
          box(30 + i * 224, 179, 17, 17, color, i === 2 ? edge : color, 3)
          + label(58 + i * 224, 194, `${count} ${kind} rows`)).join('');
    },
  };
}

// Example batches, not the complete list. Each row represents one CPU job or one GPU lane group.
function packedJobs(gpu) {
  const groups = gpu ? range(4).map(g => range(8).map(i => 8 * g + i))
    : [[13, 19, 33, 52], Array(8).fill(750), [750, 258, 234, 146]];
  return {
    title: gpu ? 'Four pairs in one warp' : 'One text, three CPU batches',
    caption: gpu ? 'Four 52 × 750 pairs share a warp. Each pair gets eight lanes, each handling three consecutive 32-row blocks.'
      : 'Example: one 71-byte text, eight 64-bit lanes. Workers claim whole batches. Each tall pack uses its tallest pattern’s height.',
    max: groups.length - 1, initial: 1,
    draw(t) {
      return label(16, 25, gpu ? 'Group' : 'Batch', muted)
        + label(106, 25, gpu ? 'Warp lane numbers' : 'Pattern lengths in bytes', muted)
        + label(656, 25, gpu ? 'Pair slot' : 'Height', muted, 17, 'end')
        + groups.map((group, i) => {
          const y = 60 + i * (gpu ? 44 : 60), color = t === i ? accent : muted;
          const height = Math.ceil(Math.max(...group) / 64);
          return label(16, y + 6, gpu ? i : i ? 'Tall' : 'Flat', color)
            + range(8).map(k => box(106 + 55 * k, y - 17, 49, 34, t === i && k < group.length ? tint : 'white', edge)
              + label(130 + 55 * k, y + 6, group[k] ?? '–', color, 17, 'middle')).join('')
            + label(656, y + 6, gpu ? i : height + (height === 1 ? ' block' : ' blocks'), color, 17, 'end');
        }).join('');
    },
  };
}

function widthBuckets() {
  return {
    title: 'One pattern per lane',
    caption: 'Start with the narrowest buckets. In this 512-bit example, the last step combines all four patterns into one 64-bit-lane pack.',
    max: 4, initial: 2,
    draw(t) {
      return label(16, 30, 'Pattern', muted) + label(125, 30, 'Lane', muted)
        + label(220, 30, t === 4 ? 'Promoted layout · four of eight lanes used' : 'Initial widths · one bit per row', muted)
        + [3, 13, 26, 52].map((n, k) => {
          const y = 65 + k * 44, bits = t === 4 ? 64 : 8 << k, color = t === 4 || t === k ? accent : muted;
          return label(16, y + 6, n + ' bytes', color) + label(125, y + 6, bits + ' bits', color)
            + range(bits).map(i => box(220 + i * 7, y - 13, 5, 26, i < n ? color : 'white', i < n ? color : edge, 1)).join('');
        }).join('');
    },
  };
}

function diagonalMasks(packed) {
  const blocks = ['BAND', 'ANDA', 'DANA', 'NADA'], text = packed ? 'BANDANAB' : 'BANDANAS';
  const mask = (block, c) => c ? [...block].map(b => Number(b === c)).join('') : '·';
  return {
    title: packed ? 'Stagger the text reads' : 'Same match bits, two ways',
    caption: packed ? 'Four-bit example. Lane k reads byte t − k. Its byte class selects the matching mask for that block, without a delay line.'
      : 'Four-bit example. Each column on the right is one vector read. Lane k waits k ticks for the same bits as a direct lookup.',
    max: text.length - 1, initial: 4,
    draw(t) {
      const x = k => packed ? 324 + 95 * k : 609 - 95 * k;
      const key = k => packed ? text[k] : text[t - k];
      return label(16, 28, 'Block', muted) + label(170, 28, 'Lookup', muted, 17, 'middle')
        + label(468, 28, packed ? 'Mask table by byte class' : 'Delayed vector masks', muted, 17, 'middle')
        + '<g font-family="var(--mono)">'
        + range(4).map(k => label(x(k), 57, `${packed ? k : k ? 't−' + k : 't'} · ${key(k) || '–'}`, ink, 16, 'middle')).join('')
        + blocks.map((block, lane) => {
          const y = 82 + 38 * lane, byte = text[t - lane];
          return label(16, y + 6, `${lane} ${block}`, ink, 17)
            + box(111, y - 15, 118, 31, tint, edge)
            + label(170, y + 6, byte ? `${byte} ${mask(block, byte)}` : '·', accent, 17, 'middle', 650)
            + label(251, y + 6, byte ? '=' : '', muted, 18, 'middle')
            + range(4).map(k => {
              const selected = byte && (packed ? key(k) === byte : k === lane);
              return box(x(k) - 42, y - 15, 84, 31, selected ? tint : 'white', selected ? accent : edge)
                + label(x(k), y + 6, mask(block, key(k)), selected ? accent : muted, 17, 'middle', selected ? 700 : 450);
            }).join('');
        }).join('') + '</g>';
    },
  };
}

export function distances(pattern,text) {
  // Compute ordinary edit distance first, then display either representation exactly.
  const d = range(pattern.length + 1).map(i => [i]);
  d[0] = range(text.length + 1);
  for (let i=1;i<=pattern.length;i++) for (let j=1;j<=text.length;j++)
    d[i][j] = Math.min(d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + (pattern[i - 1] !== text[j - 1]));
  return d;
}

function matrix(id, numeric, shortPattern) {
  const [pattern, text] = numeric || shortPattern ? ['sling', 'string'] : ['string', 'sling'];
  const rows = range(pattern.length + 1), cols = range(text.length + 1);
  const d = distances(pattern,text);
  const mask = !numeric && ['U3', 'U4'].includes(id);
  const score = (i, j) => numeric ? i + j - d[i][j] : d[i][j];
  const title = numeric ? 'Numeric scores' : mask ? 'Match bits' : 'Vertical differences';
  return {
    title: `${title} · ${pattern} / ${text}`,
    caption: numeric ? 'Each cell shows S = row + column − distance. The example reveals one column at a time, not the tile schedule.'
      : mask ? 'A 1 marks a pattern row matching the current text byte. The grid shows the resulting edit distances.'
        : 'The grid shows distances. Each difference is the cell minus its upper neighbor. Two bit sets record the +1 and −1 rows.',
    max: text.length, initial: id === 'R1' ? text.length : 3,
    draw(t) {
      const x = j => 67 + j * 40, y = i => 42 + i * 27;
      const last = pattern.length, distance = d[last][t];
      const values = rows.slice(1).map(i => mask ? Number(pattern[i - 1] === text[t - 1])
        : numeric ? score(i, t) : d[i][t] - d[i - 1][t]);
      const calc = numeric ? `${last} + ${t} − ${score(last, t)}`
        : `${t} + ${values.filter(v => v === 1).length} − ${values.filter(v => v === -1).length}`;
      return cols.map(j => label(x(j), 19, text[j - 1] || '∅', j === t ? accent : muted, 17, 'middle')
          + rows.map(i => box(x(j) - 18, y(i) - 12, 36, 24, j === t ? tint : 'white', j === t ? accent : edge, 4)
            + (j <= t ? label(x(j), y(i) + 6, score(i, j), j === t ? accent : ink, 16, 'middle') : '')).join('')).join('')
        + rows.map(i => label(26, y(i) + 6, pattern[i - 1] || '∅', muted, 17, 'middle')).join('')
        + ball(x(t) + 13, y(last) - 9, 5)
        + label(364, 44, mask && !t ? 'No byte yet' : title, muted)
        + values.map((v, k) => box(364 + k * 46, 60, 41, 36, tint, edge)
          + label(384 + k * 46, 84, v < 0 ? '−1' : v, accent, 17, 'middle', 650)).join('')
        + label(364, 143, t === text.length ? 'Final distance' : 'Distance to text prefix', muted)
        + label(364, 183, mask ? distance : `${calc} = ${distance}`, ink, 25, 'start', 650);
    },
  };
}

export function example(choiceId, route, gpu) {
  const packed = route === 'mp';
  if (choiceId === 'L1') return packed ? widthBuckets() : shortLane();
  if (choiceId === 'U5') return diagonalMasks(packed);
  switch (choiceId[0]) {
    case 'P': return choiceId === 'P3' ? orientation(gpu, packed) : shortcut(choiceId === 'P1');
    case 'J':
      if (packed) return !gpu && choiceId === 'J1' ? circle() : packedJobs(gpu);
      if (choiceId === 'J2') return packing(true);
      if (choiceId === 'J3' && route === 'b') return packing(false);
      return route === 'a1' || route === 'b' ? circle() : triangle(false, gpu, route);
    case 'U': return matrix(choiceId, route === 'c', packed && !gpu);
    case 'R': return choiceId === 'R1' ? matrix(choiceId, route === 'c', packed && !gpu) : triangle(true, gpu, route);
  }
}
