/* QR Code: byte mode, ECC M, versions 1–6, mask 0. No external resources. */
'use strict';
function qrEncode(text) {
  const bytes = new TextEncoder().encode(text);
  const spec = [[1,16,10],[1,28,16],[1,44,26],[2,32,18],[2,43,24],[4,27,16]];
  const vi = spec.findIndex(([blocks, data]) => bytes.length * 8 + 12 <= blocks * data * 8);
  if (vi < 0) throw new Error('QR URL too long');
  const [blocks, data, ecc] = spec[vi], version = vi + 1, n = version * 4 + 17;
  const bits = [], put = (v, len) => { for (let i = len - 1; i >= 0; i--) bits.push((v >>> i) & 1); };
  put(4, 4); put(bytes.length, 8); bytes.forEach(b => put(b, 8));
  const cap = blocks * data * 8;
  put(0, Math.min(4, cap - bits.length));
  while (bits.length % 8) bits.push(0);
  const words = [];
  for (let i = 0; i < bits.length; i += 8) words.push(bits.slice(i, i + 8).reduce((a,b) => a * 2 + b, 0));
  for (let pad = 0; words.length < cap / 8; pad++) words.push(pad % 2 ? 0x11 : 0xec);
  // Reed–Solomon in GF(256), primitive polynomial x^8+x^4+x^3+x^2+1.
  const mul = (a,b) => { let r = 0; for (; b; b >>>= 1) { if (b & 1) r ^= a; a = (a << 1) ^ ((a & 128) ? 0x11d : 0); } return r; };
  let gen = [1], root = 1;
  for (let i = 0; i < ecc; i++) {
    const next = Array(gen.length + 1).fill(0);
    gen.forEach((v,j) => { next[j] ^= v; next[j+1] ^= mul(v,root); });
    gen = next; root = mul(root,2);
  }
  const chunks = [], parity = [];
  for (let b = 0; b < blocks; b++) {
    const part = words.slice(b * data, (b + 1) * data), rem = [...part, ...Array(ecc).fill(0)];
    for (let i = 0; i < data; i++) { const v = rem[i]; gen.forEach((g,j) => { rem[i+j] ^= mul(g,v); }); }
    chunks.push(part); parity.push(rem.slice(data));
  }
  const stream = [];
  for (let i = 0; i < data; i++) for (let b = 0; b < blocks; b++) stream.push(chunks[b][i]);
  for (let i = 0; i < ecc; i++) for (let b = 0; b < blocks; b++) stream.push(parity[b][i]);
  const matrix = Array.from({length:n}, () => Array(n).fill(false));
  const fixed = Array.from({length:n}, () => Array(n).fill(false));
  const set = (x,y,v) => { if (x >= 0 && x < n && y >= 0 && y < n) { matrix[y][x] = !!v; fixed[y][x] = true; } };
  for (let i = 0; i < n; i++) { set(6,i,i % 2 === 0); set(i,6,i % 2 === 0); }
  for (const [x,y] of [[3,3],[n-4,3],[3,n-4]]) {
    for (let dy = -4; dy <= 4; dy++) for (let dx = -4; dx <= 4; dx++) {
      const d = Math.max(Math.abs(dx),Math.abs(dy)); set(x+dx,y+dy,d !== 2 && d !== 4);
    }
  }
  if (version > 1) {
    const c = n - 7;
    for (let y = -2; y <= 2; y++) for (let x = -2; x <= 2; x++) set(c+x,c+y,Math.max(Math.abs(x),Math.abs(y)) !== 1);
  }
  // M = 00, mask = 000; BCH format bits XOR 0x5412 = 0x5412.
  const fmt = 0x5412, bit = i => (fmt >>> i) & 1;
  for (let i = 0; i <= 5; i++) set(8,i,bit(i));
  set(8,7,bit(6)); set(8,8,bit(7)); set(7,8,bit(8));
  for (let i = 9; i < 15; i++) set(14-i,8,bit(i));
  for (let i = 0; i < 8; i++) set(n-1-i,8,bit(i));
  for (let i = 8; i < 15; i++) set(8,n-15+i,bit(i));
  set(8,n-8,true);
  let pos = 0, up = true;
  for (let right = n - 1; right >= 1; right -= 2) {
    if (right === 6) right = 5;
    for (let v = 0; v < n; v++) {
      const y = up ? n-1-v : v;
      for (let j = 0; j < 2; j++) {
        const x = right-j;
        if (!fixed[y][x]) { const value = pos < stream.length * 8 ? (stream[pos >>> 3] >>> (7 - (pos & 7))) & 1 : 0; pos++; matrix[y][x] = !!(value ^ ((x+y) % 2 === 0)); }
      }
    }
    up = !up;
  }
  return matrix;
}
function qrSvg(text, label) {
  const m = qrEncode(text), n = m.length;
  let path = '';
  m.forEach((row,y) => row.forEach((v,x) => { if (v) path += `M${x+4},${y+4}h1v1h-1z`; }));
  return `<svg xmlns="http://www.w3.org/2000/svg" role="img" aria-label="${esc(label)}" viewBox="0 0 ${n+8} ${n+8}" shape-rendering="crispEdges"><rect width="100%" height="100%" fill="#fff"/><path d="${path}" fill="#000"/></svg>`;
}
