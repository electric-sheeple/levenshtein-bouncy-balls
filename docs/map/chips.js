import {partName,parts} from './diagram.js';
import {flowChip} from './traffic.js';

// Counts describe the hardware, not achieved throughput or utilization.
// SM counts = published CUDA cores / FP32 cores per SM for that generation.
const spark='https://docs.nvidia.com/dgx/dgx-spark/dgx-spark.pdf#page=14';
const processors={
  ryzen:{
    name:'Zen 5 · stacked cache', cores:16, simd:512, facts:['2 × 8 cores','128 MB L3','DDR5'],
    clue:'Two eight-core chiplets have separate L3 caches. The raised stack marks the extra cache on one chiplet. Eight workers can fit in one group; sixteen span both.',
    source:'https://www.amd.com/en/products/processors/desktops/ryzen/9000-series/amd-ryzen-9-9950x3d.html'
  },
  i9:{
    name:'Cascade Lake-X · mesh', cores:18, simd:512, facts:['18 cores','24.75 MB cache','4 DDR4 channels'],
    clue:'Look for a wide, regular mesh rather than two chiplets. Even the largest team here uses only 16 of 18 physical cores. The grid shows the count, not the die layout.',
    source:'https://www.intel.com/content/www/us/en/products/sku/198017/intel-core-i910980xe-extreme-edition-processor-24-75m-cache-3-00-ghz/specifications.html'
  },
  gb10:{
    name:'GB10 · two core types', cores:20, simd:128, facts:['10 X925','10 A725','128 GB unified'],
    clue:'The two sizes distinguish Arm core types, grouped here for comparison. The first ten workers use X925s. A team of twenty also uses the A725s. CPU and GPU share system memory.',
    source:spark
  },
  ada:{
    name:'Ada · compact accelerator', sms:22, facts:['2,816 CUDA cores','16 GB GDDR6','128-bit bus'],
    clue:'The compact card has fewer streaming multiprocessors (SMs) than the other GPUs shown. A warp is still 32 threads; fewer SMs does not mean a narrower warp.',
    source:'https://www.pny.com/file%20library/company/support/product%20brochures/geforce%20graphics/english/proviz-rtx-2000e-ada-datasheet-partner-us-3307454-r4.pdf#page=2'
  },
  titan:{
    name:'Turing · wide accelerator', sms:72, facts:['4,608 CUDA cores','24 GB GDDR6','384-bit bus'],
    clue:'The long card emphasizes its many SMs and wide memory interface. Turing has fewer FP32 cores per SM than Ada. Counting SMs alone will not predict the fastest scan.',
    source:'https://developer.nvidia.com/titan-rtx'
  },
  'gb10-gpu':{
    name:'Blackwell · unified memory', sms:48, facts:['6,144 CUDA cores','128 GB unified','256-bit bus'],
    clue:'The Arm host sits beside the GPU. Both share the same 128 GB pool, unlike the two discrete cards. Sharing storage does not remove synchronization or the cost of moving bytes.',
    source:spark
  }
};

function role(id,t,p) {
  const cpu={
    scheduler:'Workers claim jobs. Large claims reduce queue traffic but can leave a worker finishing a long job alone.',
    cores:'Gold marks indicate the number of workers in the selected run, not their physical locations. Each worker can issue instructions that operate on several lanes.',
    lanes:'A '+p.simd+'-bit vector holds '+p.simd/64+' values of 64 bits or '+p.simd/8+' bytes. A lane can own a pair, or it can pass information to its neighbor.',
    registers:'A worker needs the current state and carries close to the arithmetic. Overlapping scans keeps more independent work ready, but also more values live.',
    cache:'Reusing a pattern’s masks across text bytes or pairs avoids building them again. A larger table can displace other data a worker needs.',
    memory:'The input bytes, job descriptors and output distances reside in memory. Keeping partial scores in registers avoids writing every matrix cell here.'
  };
  const gpu={
    host:'The host ranks words, packs and copies the input, then launches the grid. After synchronization it copies the mapped scores into the result array.',
    scheduler:'A grid sends blocks of threads to streaming multiprocessors. More independent blocks give the scheduler more work to choose from.',
    cores:'Each SM schedules groups of 32 threads called warps. The array represents SM capacity, not how many warps were active in this run.',
    lanes:'A warp has 32 lanes. Neighboring lanes can exchange a carry by shuffle. If only a few rows need work, assigning a whole warp to one pair can waste lanes.',
    registers:'Each thread keeps live values in registers. More values per thread can leave less room for other warps on the same SM.',
    cache:'Shared memory is scratch space visible to a block. Threads can exchange tile edges or reuse masks here, but must coordinate their reads and writes.',
    memory:'This is the address space for list data, descriptors and results. It is not the small shared-memory scratch area local to a block.'
  };
  return (t.gpu?gpu:cpu)[id];
}

export function chipSummary(t) {
  const p=processors[t.device];
  return t.gpu ? p.sms+' SMs · '+p.facts[1] : t.count+' / '+p.cores+' cores · '+p.simd+'-bit SIMD';
}

export function chipPanel(t,part,uses) {
  const p=processors[t.device];
  const count=t.gpu?p.sms:p.cores, max=t.gpu?72:20;
  const bars=Array.from({length:max},(_,i)=>`<i class="${i>=count?'absent':t.gpu?'sm':i<t.count?'worker':'spare'}"></i>`).join('');
  return `<section class="silicon"><div class="f-line"><span class="f-micro">${p.name}</span><a href="${p.source}">Specs ↗</a></div>
    <h2>${t.name}</h2><p>${chipSummary(t)}</p>
    <div class="resource-gauge ${t.gpu?'gpu':''}" aria-hidden="true">${bars}</div>
    <p class="f-note">${t.gpu?'One bar per SM · scale to 72':'Gold: team size · blue: remaining cores · scale to 20'}</p>
    </section>
    <section class="f-hardware"><div class="f-line"><h2>${partName(part,t.gpu)}</h2>
      <button data-command="focus">Focus ↗</button></div>
      <p>${role(part,t,p)}</p>
      <div class="hardware-links">${Object.keys(parts).filter(k=>t.gpu||k!=='host').map(k=>
        `<button data-resource="${k}" aria-pressed="${part===k}">${partName(k,t.gpu)}</button>`).join('')}</div>
      <h3>Decisions using this resource</h3>
      <div class="resource-uses">${uses.length?uses.map(c=>`<div>
        <button data-jump="${c.id}">${c.id} · ${c.title} ↗</button>${flowChip(c.flow)}</div>`).join('')
        :'<p class="f-note">None on this path.</p>'}</div>
    </section>
    <section class="cutaway"><h3>Reading the cutaway</h3>
      <div class="specs">${p.facts.map(v=>`<span>${v}</span>`).join('')}</div>
      <p>${p.clue}</p>
      <p class="f-note">Symbolic cutaway, not to scale. Light shows a relationship, not measured load.
      ${t.gpu?'<a href="https://github.com/NVIDIA/cuda-samples/blob/master/Common/helper_cuda.h">Cores per SM</a> vary by generation.':''}</p>
    </section>`;
}
