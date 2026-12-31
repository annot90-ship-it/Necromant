import * as THREE from 'three';

export interface WingedLionTextureSet {
  lionFurMap: THREE.CanvasTexture;
  lionFurBump: THREE.CanvasTexture;
  maneMap: THREE.CanvasTexture;
  maneBump: THREE.CanvasTexture;
  lesserCovertMap: THREE.CanvasTexture;
  medianCovertMap: THREE.CanvasTexture;
  flightFeatherMap: THREE.CanvasTexture;
  wingPlumageMap: THREE.CanvasTexture;
  saddleLeatherMap: THREE.CanvasTexture;
  lionMedallionMap: THREE.CanvasTexture;
  muzzleDotsMap: THREE.CanvasTexture;
  dispose: () => void;
}

function seededRand(seed: number): () => number {
  let s = seed >>> 0;
  return () => {
    s = (s * 1664525 + 1013904223) >>> 0;
    return s / 4294967296;
  };
}

function createLionFurTextures(maxAnisotropy: number): {
  map: THREE.CanvasTexture;
  bump: THREE.CanvasTexture;
} {
  const size = 256;
  const c = document.createElement('canvas');
  c.width = size;
  c.height = size;
  const ctx = c.getContext('2d')!;

  const b = document.createElement('canvas');
  b.width = size;
  b.height = size;
  const bCtx = b.getContext('2d')!;

  const rand = seededRand(5103);

  // Plush warm golden-tawny lion coat matching the turnaround sheet
  const grad = ctx.createLinearGradient(0, 0, 0, size);
  grad.addColorStop(0, '#dfa554');
  grad.addColorStop(0.5, '#e6b162');
  grad.addColorStop(1, '#ce8e3e');
  ctx.fillStyle = grad;
  ctx.fillRect(0, 0, size, size);

  bCtx.fillStyle = '#808080';
  bCtx.fillRect(0, 0, size, size);

  // Soft muscular mottling
  for (let i = 0; i < 48; i++) {
    const x = rand() * size;
    const y = rand() * size;
    const r = 16 + rand() * 36;
    const rg = ctx.createRadialGradient(x, y, 2, x, y, r);
    const dark = rand() > 0.48;
    rg.addColorStop(0, dark ? 'rgba(156, 94, 34, 0.14)' : 'rgba(255, 224, 168, 0.16)');
    rg.addColorStop(1, 'rgba(0,0,0,0)');
    ctx.fillStyle = rg;
    ctx.fillRect(x - r, y - r, r * 2, r * 2);
  }

  // Dense soft directional fur strokes
  ctx.lineCap = 'round';
  bCtx.lineCap = 'round';
  for (let i = 0; i < 2800; i++) {
    const x = rand() * size;
    const y = rand() * size;
    const len = 5 + rand() * 10;
    const drift = (rand() - 0.5) * 2.5;
    const shade = rand();
    if (shade < 0.30) {
      ctx.strokeStyle = `rgba(148, 86, 28, ${0.14 + rand() * 0.15})`;
      bCtx.strokeStyle = 'rgba(58,58,58,0.22)';
    } else if (shade < 0.72) {
      ctx.strokeStyle = `rgba(232, 180, 102, ${0.18 + rand() * 0.2})`;
      bCtx.strokeStyle = 'rgba(165,165,165,0.22)';
    } else {
      ctx.strokeStyle = `rgba(252, 224, 172, ${0.16 + rand() * 0.18})`;
      bCtx.strokeStyle = 'rgba(215,215,215,0.24)';
    }
    ctx.lineWidth = 0.8 + rand() * 1.1;
    ctx.beginPath();
    ctx.moveTo(x, y);
    ctx.lineTo(x + drift, y + len);
    ctx.stroke();

    bCtx.lineWidth = 1.0;
    bCtx.beginPath();
    bCtx.moveTo(x, y);
    bCtx.lineTo(x + drift, y + len);
    bCtx.stroke();
  }

  const map = new THREE.CanvasTexture(c);
  map.colorSpace = THREE.SRGBColorSpace;
  map.wrapS = THREE.RepeatWrapping;
  map.wrapT = THREE.RepeatWrapping;
  map.anisotropy = maxAnisotropy;

  const bump = new THREE.CanvasTexture(b);
  bump.wrapS = THREE.RepeatWrapping;
  bump.wrapT = THREE.RepeatWrapping;
  bump.anisotropy = maxAnisotropy;
  return { map, bump };
}

function createManeTextures(maxAnisotropy: number): {
  map: THREE.CanvasTexture;
  bump: THREE.CanvasTexture;
} {
  const w = 256;
  const h = 256;
  const c = document.createElement('canvas');
  c.width = w;
  c.height = h;
  const ctx = c.getContext('2d')!;

  const b = document.createElement('canvas');
  b.width = w;
  b.height = h;
  const bCtx = b.getContext('2d')!;

  const rand = seededRand(8147);

  // Rich warm chestnut-brown lion mane matching the turnaround close-up
  const grad = ctx.createLinearGradient(0, 0, 0, h);
  grad.addColorStop(0.0, '#9c5a27');
  grad.addColorStop(0.38, '#6e3a17');
  grad.addColorStop(0.76, '#48230d');
  grad.addColorStop(1.0, '#301507');
  ctx.fillStyle = grad;
  ctx.fillRect(0, 0, w, h);

  bCtx.fillStyle = '#707070';
  bCtx.fillRect(0, 0, w, h);

  ctx.lineCap = 'round';
  bCtx.lineCap = 'round';
  // Thick wavy sculpted lion mane locks with sunlit amber highlights and deep grooves
  for (let i = 0; i < 1100; i++) {
    const x = rand() * w;
    const y0 = rand() * h * 0.65;
    const len = 42 + rand() * 140;
    const bend = (rand() - 0.5) * 26;
    const t = rand();
    if (t < 0.30) {
      ctx.strokeStyle = `rgba(38, 16, 6, ${0.42 + rand() * 0.2})`;
      bCtx.strokeStyle = 'rgba(30,30,30,0.45)';
    } else if (t < 0.68) {
      ctx.strokeStyle = `rgba(128, 70, 28, ${0.34 + rand() * 0.2})`;
      bCtx.strokeStyle = 'rgba(155,155,155,0.4)';
    } else {
      ctx.strokeStyle = `rgba(196, 128, 56, ${0.30 + rand() * 0.22})`;
      bCtx.strokeStyle = 'rgba(235,235,235,0.45)';
    }
    const lw = 1.2 + rand() * 2.2;
    ctx.lineWidth = lw;
    ctx.beginPath();
    ctx.moveTo(x, y0);
    ctx.quadraticCurveTo(x + bend, y0 + len * 0.52, x + bend * 0.35, y0 + len);
    ctx.stroke();

    bCtx.lineWidth = lw * 1.1;
    bCtx.beginPath();
    bCtx.moveTo(x, y0);
    bCtx.quadraticCurveTo(x + bend, y0 + len * 0.52, x + bend * 0.35, y0 + len);
    bCtx.stroke();
  }

  const map = new THREE.CanvasTexture(c);
  map.colorSpace = THREE.SRGBColorSpace;
  map.wrapS = THREE.RepeatWrapping;
  map.wrapT = THREE.RepeatWrapping;
  map.anisotropy = maxAnisotropy;

  const bump = new THREE.CanvasTexture(b);
  bump.wrapS = THREE.RepeatWrapping;
  bump.wrapT = THREE.RepeatWrapping;
  bump.anisotropy = maxAnisotropy;
  return { map, bump };
}

/**
 * Generates an alpha-masked broad, solid, rounded eagle feather blade matching the
 * turnaround's unmistakable 3-tier color contrast:
 * - 'lesser': warm tawny-golden rounded upper covert
 * - 'median': rich warm amber-chestnut scalloped mid covert
 * - 'flight': deep espresso / dark chocolate primary & secondary flight feather!
 */
function createTurnaroundFeatherTexture(
  tier: 'lesser' | 'median' | 'flight',
  maxAnisotropy: number
): THREE.CanvasTexture {
  const w = 256; // U: 0 = base, 1 = tip
  const h = 128; // V: 0 = top edge, 1 = bottom edge
  const c = document.createElement('canvas');
  c.width = w;
  c.height = h;
  const ctx = c.getContext('2d')!;
  const rand = seededRand(tier === 'lesser' ? 301 : tier === 'median' ? 602 : 903);

  ctx.clearRect(0, 0, w, h);

  const midY = h * 0.5;
  const drawOutline = () => {
    ctx.beginPath();
    ctx.moveTo(0, midY);
    if (tier === 'flight') {
      // Broad dark flight feather with fuller waist & clean slightly-tapered rounded eagle tip
      ctx.bezierCurveTo(w * 0.14, h * 0.08, w * 0.58, h * 0.04, w * 0.90, h * 0.24);
      ctx.quadraticCurveTo(w * 0.99, h * 0.44, w * 0.98, h * 0.52);
      ctx.quadraticCurveTo(w * 0.95, h * 0.72, w * 0.78, h * 0.88);
      ctx.bezierCurveTo(w * 0.48, h * 0.98, w * 0.14, h * 0.92, 0, midY);
    } else {
      // Lush rounded overlapping covert paddle!
      ctx.bezierCurveTo(w * 0.15, h * 0.06, w * 0.62, h * 0.04, w * 0.88, h * 0.20);
      ctx.quadraticCurveTo(w * 0.99, h * 0.50, w * 0.88, h * 0.80);
      ctx.bezierCurveTo(w * 0.62, h * 0.96, w * 0.15, h * 0.94, 0, midY);
    }
    ctx.closePath();
  };

  ctx.save();
  drawOutline();
  ctx.clip();

  const g = ctx.createLinearGradient(0, 0, w, 0);
  if (tier === 'lesser') {
    g.addColorStop(0.0, '#d89b4e');
    g.addColorStop(0.55, '#b87634');
    g.addColorStop(0.88, '#8a4e21');
    g.addColorStop(1.0, '#6a3816');
  } else if (tier === 'median') {
    g.addColorStop(0.0, '#c9863e');
    g.addColorStop(0.45, '#9d5d28');
    g.addColorStop(0.82, '#693919');
    g.addColorStop(1.0, '#492510');
  } else {
    // Rich dark chocolate-espresso matching the outer wings in the reference sheet!
    g.addColorStop(0.0, '#61402a');
    g.addColorStop(0.32, '#4a2f1d');
    g.addColorStop(0.76, '#362113');
    g.addColorStop(1.0, '#22130a');
  }
  ctx.fillStyle = g;
  ctx.fillRect(0, 0, w, h);

  // Subtle rim highlight along top/outer edge so overlapping feathers separate crisply!
  const edgeGrad = ctx.createLinearGradient(0, 0, 0, h);
  edgeGrad.addColorStop(0, tier === 'flight' ? 'rgba(138,94,60,0.22)' : 'rgba(255,220,158,0.28)');
  edgeGrad.addColorStop(0.5, 'rgba(0,0,0,0)');
  edgeGrad.addColorStop(1, 'rgba(16,8,3,0.42)');
  ctx.fillStyle = edgeGrad;
  ctx.fillRect(0, 0, w, h);

  // Fine diagonal eagle feather barbs
  ctx.lineCap = 'round';
  for (let x = 4; x < w - 4; x += 2.6) {
    const light = rand() > 0.48;
    ctx.strokeStyle =
      tier === 'flight'
        ? light
          ? 'rgba(128, 88, 56, 0.20)'
          : 'rgba(20, 10, 4, 0.30)'
        : light
          ? 'rgba(250, 212, 146, 0.22)'
          : 'rgba(64, 32, 10, 0.26)';
    ctx.lineWidth = 1.05;
    ctx.beginPath();
    ctx.moveTo(x, midY);
    ctx.lineTo(x + 12, 2);
    ctx.moveTo(x, midY);
    ctx.lineTo(x + 12, h - 2);
    ctx.stroke();
  }

  // Distinct central feather shaft (rachis)
  ctx.beginPath();
  ctx.moveTo(0, midY);
  ctx.lineTo(w - 6, midY);
  ctx.strokeStyle = tier === 'flight' ? 'rgba(148, 106, 72, 0.65)' : 'rgba(244, 210, 152, 0.62)';
  ctx.lineWidth = 2.6;
  ctx.stroke();

  ctx.restore();

  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  tex.anisotropy = maxAnisotropy;
  return tex;
}

function createWingPlumageTexture(maxAnisotropy: number): THREE.CanvasTexture {
  const size = 256;
  const c = document.createElement('canvas');
  c.width = size;
  c.height = size;
  const ctx = c.getContext('2d')!;
  const rand = seededRand(4409);

  ctx.fillStyle = '#9a5d29';
  ctx.fillRect(0, 0, size, size);

  const rows = 9;
  const cols = 8;
  const cw = size / cols;
  const ch = size / rows;
  for (let r = -1; r <= rows; r++) {
    for (let col = -1; col <= cols; col++) {
      const cx = (col + (r % 2 === 0 ? 0 : 0.5)) * cw;
      const cy = r * ch;
      const rad = cw * 0.66;
      const fg = ctx.createRadialGradient(cx, cy - rad * 0.2, 2, cx, cy, rad);
      fg.addColorStop(0, '#d89a50');
      fg.addColorStop(0.68, '#975a26');
      fg.addColorStop(1, '#4c2810');
      ctx.fillStyle = fg;
      ctx.beginPath();
      ctx.arc(cx + (rand() - 0.5) * 2, cy, rad, 0, Math.PI * 2);
      ctx.fill();

      ctx.strokeStyle = 'rgba(255, 224, 162, 0.22)';
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.arc(cx, cy, rad * 0.88, 0.25, Math.PI - 0.25);
      ctx.stroke();
    }
  }

  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  tex.wrapS = THREE.RepeatWrapping;
  tex.wrapT = THREE.RepeatWrapping;
  tex.anisotropy = maxAnisotropy;
  return tex;
}

function createSaddleLeatherTexture(maxAnisotropy: number): THREE.CanvasTexture {
  const size = 256;
  const c = document.createElement('canvas');
  c.width = size;
  c.height = size;
  const ctx = c.getContext('2d')!;
  const rand = seededRand(6129);

  ctx.fillStyle = '#3c2a24';
  ctx.fillRect(0, 0, size, size);

  for (let i = 0; i < 1600; i++) {
    const x = rand() * size;
    const y = rand() * size;
    const r = 1 + rand() * 2.5;
    ctx.fillStyle =
      rand() > 0.5 ? 'rgba(92, 64, 52, 0.22)' : 'rgba(24, 15, 12, 0.28)';
    ctx.beginPath();
    ctx.arc(x, y, r, 0, Math.PI * 2);
    ctx.fill();
  }

  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  tex.wrapS = THREE.RepeatWrapping;
  tex.wrapT = THREE.RepeatWrapping;
  tex.anisotropy = maxAnisotropy;
  return tex;
}

/**
 * Embossed round antique-gold medallion with roaring lion crest silhouette
 * matching the chest harness AND both saddle skirt emblems in the reference!
 */
function createLionMedallionTexture(maxAnisotropy: number): THREE.CanvasTexture {
  const size = 256;
  const c = document.createElement('canvas');
  c.width = size;
  c.height = size;
  const ctx = c.getContext('2d')!;
  const cx = size / 2;
  const cy = size / 2;

  // Dark aged bronze recessed disc
  const bg = ctx.createRadialGradient(cx - 18, cy - 18, 12, cx, cy, 120);
  bg.addColorStop(0, '#5d421e');
  bg.addColorStop(0.75, '#2c1e0d');
  bg.addColorStop(1, '#1a1107');
  ctx.fillStyle = bg;
  ctx.fillRect(0, 0, size, size);

  // Outer sculpted gold ring
  ctx.strokeStyle = '#dfb054';
  ctx.lineWidth = 18;
  ctx.beginPath();
  ctx.arc(cx, cy, 108, 0, Math.PI * 2);
  ctx.stroke();

  ctx.strokeStyle = '#f6d88a';
  ctx.lineWidth = 4;
  ctx.beginPath();
  ctx.arc(cx, cy, 98, 0, Math.PI * 2);
  ctx.stroke();

  ctx.strokeStyle = '#8b6020';
  ctx.lineWidth = 4;
  ctx.beginPath();
  ctx.arc(cx, cy, 118, 0, Math.PI * 2);
  ctx.stroke();

  // Embossed golden lion head + flared mane emblem
  const g = ctx.createLinearGradient(cx, cy - 75, cx, cy + 75);
  g.addColorStop(0, '#fbe092');
  g.addColorStop(0.55, '#d59d3a');
  g.addColorStop(1, '#8c5d18');
  ctx.fillStyle = g;

  // Mane burst silhouette
  ctx.beginPath();
  const spikes = 14;
  for (let i = 0; i < spikes * 2; i++) {
    const a = (i / (spikes * 2)) * Math.PI * 2 - Math.PI / 2;
    const rad = i % 2 === 0 ? 78 : 54;
    const px = cx + Math.cos(a) * rad;
    const py = cy + Math.sin(a) * rad;
    if (i === 0) ctx.moveTo(px, py);
    else ctx.lineTo(px, py);
  }
  ctx.closePath();
  ctx.fill();

  // Lion face relief inside mane
  ctx.fillStyle = '#472d10';
  ctx.beginPath();
  ctx.arc(cx, cy + 4, 38, 0, Math.PI * 2);
  ctx.fill();

  ctx.fillStyle = '#f1ca70';
  ctx.beginPath();
  ctx.ellipse(cx, cy + 6, 30, 34, 0, 0, Math.PI * 2);
  ctx.fill();

  // Dark carved eyes & feline nose
  ctx.fillStyle = '#2d1a08';
  ctx.beginPath();
  ctx.ellipse(cx - 12, cy - 4, 5, 3.5, 0.25, 0, Math.PI * 2);
  ctx.ellipse(cx + 12, cy - 4, 5, 3.5, -0.25, 0, Math.PI * 2);
  ctx.fill();

  ctx.beginPath();
  ctx.moveTo(cx - 8, cy + 10);
  ctx.lineTo(cx + 8, cy + 10);
  ctx.lineTo(cx, cy + 19);
  ctx.closePath();
  ctx.fill();

  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  tex.anisotropy = maxAnisotropy;
  return tex;
}

function createMuzzleDotsTexture(maxAnisotropy: number): THREE.CanvasTexture {
  const size = 128;
  const c = document.createElement('canvas');
  c.width = size;
  c.height = size;
  const ctx = c.getContext('2d')!;
  ctx.fillStyle = '#f3dfc0';
  ctx.fillRect(0, 0, size, size);

  // Authentic lion whisker-pad follicle dots
  ctx.fillStyle = 'rgba(54, 32, 18, 0.65)';
  for (let row = 0; row < 3; row++) {
    for (let col = 0; col < 4; col++) {
      ctx.beginPath();
      ctx.arc(30 + col * 20, 42 + row * 16 + (col % 2) * 3, 2.3, 0, Math.PI * 2);
      ctx.fill();
    }
  }

  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  tex.anisotropy = maxAnisotropy;
  return tex;
}

export function createWingedLionTextures(maxAnisotropy = 4): WingedLionTextureSet {
  const { map: lionFurMap, bump: lionFurBump } = createLionFurTextures(maxAnisotropy);
  const { map: maneMap, bump: maneBump } = createManeTextures(maxAnisotropy);
  const lesserCovertMap = createTurnaroundFeatherTexture('lesser', maxAnisotropy);
  const medianCovertMap = createTurnaroundFeatherTexture('median', maxAnisotropy);
  const flightFeatherMap = createTurnaroundFeatherTexture('flight', maxAnisotropy);
  const wingPlumageMap = createWingPlumageTexture(maxAnisotropy);
  const saddleLeatherMap = createSaddleLeatherTexture(maxAnisotropy);
  const lionMedallionMap = createLionMedallionTexture(maxAnisotropy);
  const muzzleDotsMap = createMuzzleDotsTexture(maxAnisotropy);

  return {
    lionFurMap,
    lionFurBump,
    maneMap,
    maneBump,
    lesserCovertMap,
    medianCovertMap,
    flightFeatherMap,
    wingPlumageMap,
    saddleLeatherMap,
    lionMedallionMap,
    muzzleDotsMap,
    dispose: () => {
      lionFurMap.dispose();
      lionFurBump.dispose();
      maneMap.dispose();
      maneBump.dispose();
      lesserCovertMap.dispose();
      medianCovertMap.dispose();
      flightFeatherMap.dispose();
      wingPlumageMap.dispose();
      saddleLeatherMap.dispose();
      lionMedallionMap.dispose();
      muzzleDotsMap.dispose();
    },
  };
}
