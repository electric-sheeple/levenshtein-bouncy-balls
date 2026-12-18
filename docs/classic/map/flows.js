// Directions are relative to the selected decision. A line is a logical input,
// output or use of a resource, not a measured transfer, cache hit or register count.
const read = (part,label,detail) => ({part,direction:'in',label,detail});
const write = (part,label,detail) => ({part,direction:'out',label,detail});
const use = (part,label,detail) => ({part,direction:'use',label,detail});

export function hardwareFlows(id,route,t,mode) {
  const {gpu,device,count} = t;
  const a1 = route==='a1', b = route==='b', a2 = route==='a2', c = route==='c', mp = route==='mp';
  const narrow = device==='gb10', hit = mp && mode==='repeat';
  switch (id) {
    case 'P1':
      if (a2) return [
        ...(gpu ? [use('host','Run test','The host flags words made of one repeated byte while packing the input.')] : []),
        read('memory','Packed words','The scan reads the run flag and counts matches in the other word.'),
        gpu ? use('lanes','Match count','Lanes count every 32nd byte and add their counts with shuffles.')
          : use('cores','Match count','The worker counts matching bytes before entering the panel loop.'),
      ];
      if (gpu) return [hit
        ? read('host','Saved distance','After validating the list, the host restores the run answer without launching a scan.')
        : use('host','Run histogram','The host counts the run byte in the other word and writes the answer before launch.')];
      if (mp && hit) return [read('memory','Saved counts','The CPU recomputes the distance from saved lengths and run-byte counts.')];
      return [
        read('memory','Word bytes','The scan needs only the run length and the frequency of its byte in the other word.'),
        (a1 || b) && !narrow && count>1
          ? use('lanes','Byte comparison','For run-owned jobs, a vector comparison counts matches in chunks of 64 bytes.')
          : use('cores','Byte counts','The CPU builds counts that several run pairs can reuse.'),
      ];
    case 'P2':
      if (gpu) return [hit
        ? read('host','Saved distance','The host restores the shortcut answer instead of testing the byte sets again.')
        : use('host','Byte sets','The host intersects two 256-bit sets and omits disjoint pairs from the GPU work list.')];
      if (hit) return [read('memory','Shortcut type','The cached shortcut type tells the CPU when to return the longer length.')];
      return [a1
        ? read('memory','Byte ranges','A text and a pattern band with nonoverlapping byte ranges need no scan.')
        : read('memory','Byte sets','The CPU intersects the two byte sets before adding a pair to the work list.')];
    case 'P3':
      if (a2) return [
        read('memory','Word lengths','The sorted length records identify the longer word of the pair.'),
        gpu ? use('cores','Panel capacity','The warp swaps the words when the longer pattern would exceed 1,024 rows.')
          : use('cores','Shorter scan','The worker keeps the longer pattern even if it takes multiple panels.'),
      ];
      if (gpu) return [hit
        ? read('memory','Pair descriptor','The stored GPU descriptor already names the pattern and text.')
        : use('host','Pattern choice','The host assigns the longer word to the pattern in each fast GPU descriptor.')];
      return [hit
        ? read('memory','Batch layout','Saved batches already group patterns under their chosen text.')
        : read('memory','Word lengths','For unequal lengths the CPU uses the shorter pattern only if it fits in 64 bits.')];

    case 'J1':
      if (gpu) return hit ? [
        use('host','Validate list','The host checks word count, lengths and contents before reusing the GPU plan.'),
        read('memory','Saved plan','The kernels read the previous task tables without another metadata upload.'),
      ] : [
        use('host','Plan waves','The host groups pairs by lane count and blocks per lane, then sorts by text length.'),
        write('memory','Task tables','The host uploads wave slots, tall tasks and pair descriptors for the GPU.'),
      ];
      if (mp) return [
        hit ? read('memory','Saved batches','After exact input validation, the CPU reuses the groups of patterns for each text.')
          : write('memory','Text batches','The planner groups the surviving pairs by text and records their output slots.'),
        write('scheduler','Batch jobs','The CPU submits one frame per batch, even when reusing the plan.'),
      ];
      return [
        read('scheduler',a1?'Text job ID':'Tile ID',a1?'A job index identifies a text and the pattern bands it owns.'
          :'A tile index selects a group of comparisons for the next worker.'),
        use('cores','Pair ownership','One worker processes the assigned comparisons without duplicating the opposite triangle.'),
      ];
    case 'J2':
      if (mp) return [
        read('memory','Batch kind','The batch descriptor separates one-block patterns from taller patterns.'),
        use('cores','Separate jobs','Different workers can scan short and tall batches of the same text.'),
      ];
      return [
        read('memory','Long-text count','The planner counts nonuniform texts longer than 64 bytes.'),
        write('scheduler','Split jobs','Short scans get separate slots when twice the team size exceeds the number of long texts.'),
      ];
    case 'J3':
      return [
        write('scheduler','Rectangle jobs',b?'A text-byte budget limits how many texts a full pack takes in one tile.'
          :'When workers outnumber long texts, eligible tall bands can be split into pack jobs.'),
        use('cache','Mask reuse','One worker can reuse a pattern table across texts rather than rebuilding it for each pair.'),
      ];
    case 'J4':
      return [
        read('scheduler',mp?'Batch ID':'Rank job ID',mp?'OpenMP assigns the next text batch to a free worker.'
          :'OpenMP gives the next strided set of ranks to a free worker.'),
        use('cores','Dynamic work','A worker that finishes early can claim more work.'),
      ];
    case 'J5':
      return [
        read('scheduler',a2?'Job slot':'Batch index',a2?'At most 96 job slots provide starting ranks for the strided scans.'
          :c?'After its first batch, a worker gets the next index from a shared atomic counter.'
          :'Each dynamically scheduled frame selects one batch.'),
        use('cores','Work per claim',a2?'The worker advances through pair ranks separated by 96 times the stream count.'
          :c?'Each claim processes a batch of similarly sized pairs together.'
          :'The worker scans up to eight flat packs or one tall pack for a common text.'),
      ];
    case 'J6':
      return [
        use('cores','Worker placement',narrow && count===20?'The first ten workers run on X925 cores and the remaining ten on A725 cores.'
          :'The benchmark pins each worker to a physical core before it receives a tile.'),
        read('scheduler','Opening tile','A worker starts at its own index in the tile list before taking dynamic claims.'),
      ];
    case 'J7':
      // MP bcc35ce: TallKernel 563–569; WaveKernel 919–949. The launch
      // supplies coordinates, not pair IDs. The wave table resolves those.
      if (mp) return [
        read('scheduler','Warp index','The warp’s linear index in the grid selects a wave or one tall task.'),
        read('lanes','Lane ID','For a packed wave, dividing the lane ID by the group width gives the pair slot within the wave.'),
        read('memory','Wave table','The wave base plus the group number indexes a table that points to the pair descriptor.'),
      ];
      if (c) return [
        read('scheduler','Block index','The first blocks each select one large pair; later blocks start groups of four small pairs.'),
        read('cores','Warp offset','For small pairs the warp number within the block picks one of its four slots.'),
        read('memory','Pair descriptor','The selected slot supplies both word addresses, lengths and the destination index.'),
      ];
      return [
        read('scheduler','Block index','Each block has one warp, so its block index is already the pair rank.'),
        use('cores','Pair lookup','The warp converts that rank into two indices in the sorted word list.'),
      ];

    case 'L1':
      return [
        read('memory',mp?'Width bucket':'Pattern offsets',mp?'The batch kind selects 8-, 16-, 32- or 64-bit lanes.'
          :'Each short pattern has a lane number and a starting bit within that lane.'),
        use('lanes',mp?'One per lane':'Guard rows',mp?'Each active lane scans a separate pattern without sharing carry bits.'
          :'Two blank rows stop a carry from crossing into the next pattern in the same lane.'),
      ];
    case 'L2':
      return [
        use('cache','Pattern table','Scans of different texts can reuse the same pattern masks.'),
        use('registers','Column state',a1 && narrow?'This build advances one text at a time, so it needs only one set of columns.'
          :'Interleaving two eligible texts keeps a separate column state live for each.'),
      ];
    case 'L3':
      return [use('lanes','Long patterns',narrow
        ? (b?'Four independent logical lanes span two native vectors instead of splitting a pattern.'
          :'The narrow build scans one text at a time rather than pairing two owners.')
        : (b?'Two owners can share a pack, or a carry can cross between two stripes of a single pattern.'
          :'Two eligible texts each use half of the vector for their pattern blocks.'))];
    case 'L4':
      return [
        use('lanes','Carry exchange',gpu?'A shuffle passes the outgoing carry to the next lane of the same pair.'
          :'A vector shift passes the carry to the next block one tick later.'),
        use('registers','Block state',mp?'Each lane tracks its own consecutive blocks before sending the last carry onward.'
          :'Each active lane keeps one block of column differences and its incoming carry live.'),
      ];
    case 'L5':
      return [
        use('cores','Scan overlap',narrow?'The GB10 build runs one diagonal per worker at a time.'
          :'A worker can interleave two scans with matching lengths and block counts.'),
        use('registers','Live columns',narrow?'One scan needs one set of columns and carries.'
          :'Overlapping two scans keeps two independent sets of columns and carries live.'),
      ];
    case 'L6':
      if (gpu) return [
        read('memory','Group width','The wave record says how many consecutive lanes belong to one pair.'),
        use('lanes','Lane groups','A width of eight divides a 32-lane warp into four independent groups.'),
      ];
      return [
        read('memory','Batch layout',mp?'The batch specifies a lane width and which pattern slots are live.'
          :'The batch width determines how many pairs share a vector.'),
        use('lanes','Pair layout',mp?'Each active lane owns a pair, with more lanes for narrower patterns.'
          :'A vector interleaves strips from several pairs, assigning more strips to large squares.'),
      ];
    case 'L7':
      if (mp) return [
        hit ? read('memory','Saved wave','The kernel reuses the wave grouping chosen for this list.')
          : use('host','Wave packing','Only texts up to 64 bytes are candidates for sharing a warp with other pairs.'),
        use('cores','One warp','Each fast block runs one warp, which can scan several pairs if it has separate lane groups.'),
      ];
      return [
        use('host','Size partition','The host groups pairs by whether the shorter word fits in 256 bytes.'),
        use('cores','Warp assignment','Four warps share one large pair or take up to four small pairs independently.'),
        use('cache','Tile edges','For a large pair, the warps exchange tile edges through block-local buffers.'),
      ];

    case 'U1':
      return [
        use('registers',c?'Tile scores':'Difference bits',c
          ? (gpu?'The tile keeps absolute 32-bit scores along its current edges.'
            :'The vector stores byte scores relative to a tile corner.')
          :'Two live bit sets mark the rises and falls in a distance column.'),
        use('lanes',c?'Update cells':'Bit update',c?'Each lane updates a small rectangle of numeric cells.'
          :'Addition and bit operations advance many pattern rows together.'),
      ];
    case 'U2':
      return [use('lanes','Rows per block',gpu?'Each lane advances blocks of 32 pattern rows, one bit per row.'
        :mp?'Short patterns can use narrower lanes; taller patterns stack 64-row blocks.'
        :'Each 64-bit lane advances 64 pattern rows, up to 512 rows in one CPU panel.')];
    case 'U3':
      if (c) return [
        read('memory','Word bytes','The tile reads the two words rather than looking up a bit mask.'),
        use('lanes','Byte equality','A match adds two to the diagonal score; a mismatch adds one.'),
      ];
      if (gpu) return [
        read('memory',mp?'Encoded bytes':'Pattern bytes',mp?'The encoded text supplies a compact byte class to select a mask row.'
          :'Each lane reads its part of the pattern to prepare the panel’s match masks.'),
        read('cache','Match masks',mp?'Waves with staged masks read the block’s row for the current byte class.'
          :'The warp intersects masks for the low and high halves of the text byte.'),
      ];
      return [
        read('memory','Mask row',a2?'Each text byte selects two four-bit lookup rows whose intersection gives the matches.'
          :mp?'The encoded text class selects a row in the compact pattern table.'
          :'The current text byte selects a row in the pattern table.'),
        use('cache','Mask reuse','The same byte can reuse a previously read table row if it is still in cache.'),
      ];
    case 'U4':
      if (gpu) return [
        hit ? read('memory','Saved masks','Regular waves reuse device masks without launching the preparation kernel.')
          : write('memory','Class masks','The preparation kernel writes a mask for each requested class and pattern block.'),
        write('cache','Tall-pair masks','Tall tasks rebuild their own masks in shared memory on every scan.'),
      ];
      if (hit) return [read('memory','Saved masks','A validated repeat uses saved CPU masks instead of rebuilding them.')];
      return [
        write('memory','Pattern masks','The builder stores one mask bit for each pattern position in the matching byte row.'),
        mp || narrow ? use('cores','Mark bits','The CPU visits each pattern byte and sets its bit in the table.')
          : use('lanes','Vector compare','For a narrow byte range, comparing 64 pattern bytes at once produces a whole mask.'),
      ];
    case 'U5':
      if (gpu) return [
        read('cache','Staged masks','With staged data, each lane looks up the mask for its own offset in the text.'),
        use('lanes','Text offset','Lane k in a group consumes text byte t − k at tick t.'),
      ];
      return [
        read('memory','Match masks',narrow?'Each lane looks up the byte at its own text position.'
          :'A vector load gets masks for one text byte, with direct lookups for the tail.'),
        use('registers',narrow?'Lane lookups':'Mask delay',narrow?'Direct lookups avoid keeping extra mask vectors in a delay line.'
          :'The diagonal keeps earlier masks live until the corresponding lane needs them.'),
      ];
    case 'U6':
      return [
        use('lanes','Shared bounds','A block can be skipped only when no live lane still needs its rows.'),
        use('registers','Active columns','Only the active range of column blocks advances in the next section.'),
      ];
    case 'U7':
      return [
        use('lanes','Tile shape',gpu?'A warp lane updates two columns; a lane in a cooperating block updates a 6 × 1 tile.'
          :'Each lane advances an 8 × 4 tile before passing on its edges.'),
        use('registers','Local edges','The top and left edge values stay live while a lane works through the tile.'),
      ];
    case 'U8':
      if (gpu) return [use('cores','One panel',c
        ? 'The 768-row block capacity covers every benchmark pair, so no scratch row is written.'
        : 'A warp covers 1,024 rows, so no benchmark pair writes a boundary buffer.')];
      if (mp) return [use('cores','Height test','The longest benchmark pattern uses 12 blocks, below the fallback threshold of 21.')];
      if (c) return [
        write('memory','Bottom edges','The last strip saves rebased bottom edges for the next panel and final score.'),
        use('cache','Edge reuse','The next panel reads the same worker’s edge buffer, which may still be in cache.'),
      ];
      return [write('memory','Panel carries','When a second panel is needed, the last lane saves two carry bits for each text byte.')];

    case 'R1':
      if (c) return [gpu
        ? use('lanes','Corner score','The lane owning the last cell subtracts its score from the sum of the word lengths.')
        : read('memory','Edge increments','The worker sums bottom-edge increments to recover the final score.')];
      return [
        use('registers','Live row bits','The final column counts rises and falls only for real pattern rows.'),
        use('lanes',gpu?'Shuffle sum':'Column sum',gpu
          ? 'Shuffles sum the differences within the pair’s lanes before lane zero adds the text length.'
          : 'The scan adds the signed column differences to the text length.'),
      ];
    case 'R2':
      if (gpu) return [
        write('memory','Distance','The GPU writes the distance into the mapped score buffer at the original pair index.'),
        use('host','Gather scores',a2?'After the kernel finishes, the host copies the full score array to the result.'
          :'The host collects the scanned scores, leaving its shortcut answers in place.'),
      ];
      return [
        use('cores','One writer','A worker can finish out of order because each pair has its own output slot.'),
        write('memory','Distance','The worker stores the answer at the pair’s original triangular index.'),
      ];
    default: return [];
  }
}
