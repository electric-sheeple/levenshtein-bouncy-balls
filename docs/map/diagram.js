export const parts = {
  host: ['Host', 'Host'],
  scheduler: ['Job queue', 'Launch grid'],
  cores: ['CPU workers', 'SMs'],
  registers: ['Registers', 'Registers'],
  lanes: ['SIMD lanes', 'Warp lanes'],
  cache: ['Cache', 'Shared memory'],
  memory: ['Memory', 'Global memory'],
};

export const partName = (id, gpu) => parts[id][gpu ? 1 : 0];
