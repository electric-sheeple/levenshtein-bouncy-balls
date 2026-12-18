// The runner is a column cursor, not a stopwatch. Each row has an explicit
// text (or tile) offset; the last offset determines the drain ticks.
import { example } from './examples.js';

export function scene(choice, route, target, alternate) {
  if (choice.id[0] !== 'L' || choice.id === 'L1') return example(choice.id, route, target.gpu);
  const c = route === 'c';
  const mp = route === 'mp';
  const subgroups = mp && target.gpu && !alternate;
  const narrow = target.device === 'gb10';
  const canSplit = choice.id === 'L3' && route === 'b' && !narrow;
  const split = canSplit && !alternate;
  const overlap = choice.id === 'L5' && !alternate;
  const independent = c && choice.id === 'L6' && alternate;
  const diagonal = route === 'a2' || c || (mp && target.gpu);
  const delays = overlap || subgroups ? [0, 1, 0, 1] : diagonal && !independent ? [0, 1, 2, 3] :
    split ? [0, 0, 2, 2] : [0, 0, 0, 0];
  const twoTexts = choice.id === 'L2' || (choice.id === 'L3' && !narrow && !split);
  const label = i => {
    if (subgroups) return 'Pair ' + (i < 2 ? 'A' : 'B') + (i % 2 ? ' · 4–7' : ' · 0–3');
    if (split) return 'P' + (i % 2 + 1) + (i < 2 ? ' · upper' : ' · lower');
    if (overlap) return 'Pair ' + (i < 2 ? 'A' : 'B') + ' · ' + (i % 2);
    if (independent) return 'Pair ' + (i + 1);
    if (diagonal) return (c ? 'Strip ' : 'Block ') + i;
    if (twoTexts) return 'Text ' + (i < 2 ? 'A' : 'B') + ' · P' + (i % 2 + 1);
    return 'Pattern ' + (i + 1);
  };
  const [title, caption] = subgroups
    ? ['Split one warp into groups', 'Example: a 255-byte pattern and 52-byte text. Two lanes take four blocks each. Two of 16 possible pairs are shown.']
    : mp && target.gpu ? ['One warp for a long pair', 'A 750-byte pattern needs 24 blocks of 32 rows. Four of the active lanes are shown, each one tick behind its neighbor.']
    : mp ? ['One pattern per lane', 'Four patterns share a text. Short patterns can use narrower lanes. Longer patterns stack 64-row blocks inside each lane.']
    : split
    ? ['Two stripes, two ticks apart', 'Two patterns shown. Each lower stripe receives the upper stripe’s carry two text bytes later.']
    : overlap ? ['Two scans in flight', 'The first two blocks of each pair are shown. Each scan maintains its own carries.']
    : independent ? ['One pair per lane', 'Short words can use one strip per pair. All four pairs advance the same tile column in parallel.']
    : c ? ['A wave of numeric tiles', 'One pair shown. Each strip passes its bottom edge to the next strip, one tile column behind.']
    : route === 'a2' ? ['One pair, successive blocks', 'Each block trails its neighbor by one byte. A carry moves to the next lane on the next tick.']
    : twoTexts ? ['Two texts in flight', choice.id === 'L3'
      ? 'Two adjacent owners each take half the pack. Each lane advances one whole pattern. Half of the lanes are shown.'
      : 'The two texts move in step, reading the same pattern masks but keeping separate columns.']
    : ['Independent patterns', 'The same text byte advances every pattern. Carries stay inside a lane, not between patterns.'];
  return {
    title, caption, initial: 7, max: 11 + Math.max(...delays), tracks: true,
    layouts: mp ? (target.gpu ? ['Short text', 'Long pair'] : null)
      : canSplit ? ['Two stripes', 'Two owners'] : choice.id === 'L5' ? ['Two scans', 'One scan'] :
      choice.id === 'L6' ? ['Large pairs', 'Short pairs'] : null,
    draw(t, move, compact) {
      let svg = `<defs>
        <radialGradient id="ball" cx="32%" cy="20%" r="80%">
          <stop stop-color="white" stop-opacity=".85"/><stop offset=".25" stop-color="white" stop-opacity=".27"/>
          <stop offset=".6" stop-color="white" stop-opacity="0"/><stop offset="1" stop-color="#031642" stop-opacity=".28"/>
        </radialGradient>
      </defs>`;
      // On a phone, follow the cursor with a window on the same twelve columns.
      const first = compact ? Math.min(4, Math.max(0, t - 5)) : 0;
      const end = compact ? first + 8 : 12;
      const x = col => 134 + (col - first) * 41;
      svg += '<g class="axis"><text x="0" y="21">' + (c ? 'Tile column' : 'Text byte') + '</text>';
      for (let i = first; i < end; ++i) {
        svg += `<text x="${x(i)}" y="21" text-anchor="middle" ${i === t ? 'class="now"' : ''}>${i}</text>`;
      }
      svg += '</g>';
      if (t <= 11) svg += `<rect x="${x(t) - 19}" y="29" width="38" height="191" rx="8" fill="var(--accent)" opacity=".085"/>`;
      delays.forEach((delay, i) => {
        const col = t - delay, y = 52 + i * 48;
        svg += `<text y="${y + 6}" class="rowLabel">${label(i)}</text>
          <text x="${compact ? 481 : 675}" y="${y + 6}" text-anchor="end" class="axis">t${delay ? '−' + delay : ''}</text>`;
        for (let j = first; j < end; ++j) {
          const done = j <= col;
          svg += `<rect x="${x(j) - 18}" y="${y - 16}" width="36" height="32" rx="${c ? 2 : 6}"
            fill="${done ? 'var(--tint)' : 'white'}" stroke="${done ? 'var(--line)' : '#d8e1eb'}"/>`;
          if (c) svg += `<path d="M${x(j) - 18} ${y}h36m-18 -16v32" stroke="#d7dce5"/>`;
          const age = col - j;
          if (age > 0) svg += `<circle cx="${x(j)}" cy="${y}" r="${[0,8,6,4][age] || 2.5}" fill="var(--accent)" opacity="${[0,.43,.28,.18][age] || .15}"/>`;
        }
        if (col >= 0 && col <= 11) {
          svg += `<g transform="translate(${x(col)} ${y})"><g>
            ${move && col > 0 ? '<animateMotion dur=".32s" path="M-41 0 Q-20 -21 0 0"/>' : ''}
            <ellipse cy="12" rx="12" ry="3" fill="#192d58" opacity=".14"/>
            <circle r="13.5" fill="var(--accent)"/><circle r="13.5" fill="url(#ball)"/></g></g>`;
        }
      });
      return svg;
    }
  };
}

export const parts = {
  host: ['Host planner', 'Host planner'],
  scheduler: ['Job queue', 'Launch grid'],
  cores: ['CPU workers', 'Warps'],
  registers: ['Registers', 'Registers'],
  lanes: ['SIMD lanes', 'Warp lanes'],
  cache: ['Cache', 'Shared memory'],
  memory: ['Memory', 'Global memory'],
};

export const partName = (id, gpu) => parts[id][gpu ? 1 : 0];

// Functional schematic, deliberately not a die floorplan. The worker matrix
// reflects the binding; only a sample of the warp pool is shown on GPU.
export function hardware(choice, target, route) {
  const {gpu, count} = target;
  const rects = (n, fn) => Array.from({length: n}, (_, i) => fn(i)).join('');
  function region(id, x, y, w, h, content, labelX = w / 2, labelY = 23) {
    const active = choice.parts.includes(id);
    return `<g transform="translate(${x} ${y})" class="component ${active ? 'hot' : ''}"
      role="button" tabindex="0" data-part="${id}" aria-label="${partName(id, gpu)}${active ? ', involved in this decision' : ''}. Explore related decisions">
      <rect class="substrate" width="${w}" height="${h}" rx="7"/>
      <text x="${labelX}" y="${labelY}" text-anchor="middle">${partName(id, gpu)}</text>
      ${content}</g>`;
  }
  const bank = (n,x,y,w,h,step) => rects(n,i =>
    `<rect class="bit" x="${x + i*step}" y="${y}" width="${w}" height="${h}" rx="2"/>`);
  const size = gpu ? 8 : count;
  const columns = size <= 8 ? size : size / 2;
  const pitch = Math.min(20, 118 / columns);
  const grid = rects(size, i => {
    const cx = 73 + (i % columns - (columns - 1) / 2) * pitch;
    const cy = size > 8 ? 38 + 17 * Math.floor(i / columns) : 46;
    return `<rect class="bit ${i >= 10 && size === 20 ? 'little' : ''}" x="${cx - pitch * .37}" y="${cy}" width="${pitch * .74}" height="12" rx="2"/>`;
  });
  const individual = target.device === 'gb10' && !gpu ? 2 : 8;
  // Show byte lanes for C and the 64-bit layout for MP (short patterns can use narrower lanes).
  const cells = gpu ? 32 : individual * (route === 'c' ? 8 : 1);
  const rows = Math.ceil(cells / 16);
  const step = 172 / (cells / rows);
  const lanes = rects(rows, i => bank(cells / rows, 16, 35 + i * (28 / rows), step - 3, 28 / rows - 2, step));
  const bus = (x, y, n, length) => rects(n, i =>
    `<path d="M${x + i * 12} ${y} v${length}"/>`);
  const host = gpu && route === 'mp';
  return `<svg viewBox="${host ? '0 -57 420 345' : '0 0 420 288'}" role="group" aria-label="Interactive ${gpu ? 'GPU' : 'CPU'} schematic">
    ${host ? region('host',26,-52,368,40,bank(6,164,11,30,17,34),83,26) + '<path class="circuit" d="M210 -12V5"/>' : ''}
    <g class="circuit">
      ${bus(72,49,6,18)}${bus(270,49,6,18)}${bus(72,143,6,17)}${bus(270,143,6,17)}
      ${bus(72,224,6,19)}${bus(270,224,6,19)}
      <path d="M172 89h26M172 104h26M172 119h26M172 186h26M172 200h26"/>
      ${rects(10,i=>`<path d="M0 ${57+18*i} h10 l8 8h8 M420 ${57+18*i}h-10l-8 8h-8"/>`)}
    </g>
    ${region('scheduler',26,5,368,44,bank(9,161,13,16,18,21),83,28)}
    ${region('cores',26,67,146,76,grid)}
    ${region('lanes',198,67,196,76,lanes)}
    ${region('cache',26,160,146,64,bank(6,16,34,16,16,20))}
    ${region('registers',198,160,196,64,bank(8,16,33,17,7,21)+bank(8,16,44,17,7,21))}
    ${region('memory',26,243,368,40,bank(12,164,11,12,17,16),83,26)}
  </svg>`;
}
