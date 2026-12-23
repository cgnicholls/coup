// Runs the agent (wasm.cpp) away from the page, so that the page stays responsive while it thinks.
let agent;
const memory = () => new Uint8Array(agent.memory.buffer);

async function download(url, onProgress) {
  const response = await fetch(url);
  if (!response.ok) throw new Error(`${url} did not load`);
  const parts = [], reader = response.body.getReader();
  for (let size = 0; ;) {
    const { done, value } = await reader.read();
    if (done) return new Uint8Array(await new Blob(parts).arrayBuffer());
    parts.push(value);
    onProgress(size += value.length);
  }
}
const system = new Proxy({}, { get: () => () => 0 });  // the program needs nothing from its surroundings

async function load() {
  const [program, strategy] = await Promise.all([download('coup.wasm', () => {}), download('strategy.bin', size => postMessage({ loaded: Math.min(97, size / 53000) }))]);
  agent = (await WebAssembly.instantiate(program, { wasi_snapshot_preview1: system })).instance.exports;
  agent._initialize?.();
  const at = agent.reserve(strategy.length);
  memory().set(strategy, at);
  if (!agent.load(strategy.length)) throw new Error('The strategy file is broken');
}
function state() {
  const start = agent.state(), bytes = memory();
  return JSON.parse(new TextDecoder().decode(bytes.subarray(start, bytes.indexOf(0, start))));
}
onmessage = async ({ data: { id, what, args } }) => {
  try {
    if (what === 'load') await load();
    const value = what === 'load' ? 0 : agent[what](...args);
    postMessage({ id, value: what === 'load' || what === 'agentsChoice' ? value : state() });
  } catch (e) {
    postMessage({ id, error: String(e.message ?? e) });
  }
};
