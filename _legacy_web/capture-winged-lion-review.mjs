import { chromium } from 'playwright';
import { mkdir } from 'node:fs/promises';
import path from 'node:path';

const outDir = process.argv[2] || '/tmp/winged-lion-review';
await mkdir(outDir, { recursive: true });

const states = [
  { id: 'idle-folded', animation: 'Покой (сложены)' },
  { id: 'walk', animation: 'Шаг' },
  { id: 'run', animation: 'Бег' },
  { id: 'fly', animation: 'Полёт' },
  { id: 'hover', animation: 'Зависание' },
  { id: 'land', animation: 'Посадка' },
];
const views = [
  { id: 'three-quarter', preset: '3/4 Герой' },
  { id: 'side', preset: 'Сбоку' },
  { id: 'front', preset: 'Спереди' },
];

const browser = await chromium.launch({
  headless: true,
  args: [
    '--no-sandbox',
    '--enable-webgl',
    '--ignore-gpu-blocklist',
    '--use-gl=angle',
    '--use-angle=swiftshader',
    '--enable-unsafe-swiftshader',
  ],
});
try {
  const page = await browser.newPage({ viewport: { width: 1280, height: 720 }, deviceScaleFactor: 1 });
  page.on('pageerror', (error) => console.error('PAGE ERROR:', error.message));
  await page.goto('http://127.0.0.1:3000', { waitUntil: 'domcontentloaded', timeout: 120000 });
  await page.getByText('Winged_Lion_animated.glb загружен', { exact: false }).waitFor({ timeout: 120000 });
  await page.getByRole('button', { name: 'Некромант: выкл', exact: true }).click();
  await page.waitForTimeout(3500);

  for (const state of states) {
    await page.getByRole('button', { name: state.animation, exact: true }).click();
    for (const view of views) {
      await page.getByRole('button', { name: view.preset, exact: true }).click();
      await page.getByRole('button', { name: 'Скрыть панель', exact: true }).click();
      await page.waitForTimeout(1300);
      const file = path.join(outDir, `Winged_Lion_Rider_${state.id}_${view.id}.png`);
      await page.screenshot({ path: file, fullPage: false });
      console.log('SCREENSHOT', file);
      await page.getByRole('button', { name: 'Показать панель', exact: true }).click();
    }
  }
} finally {
  await browser.close();
}
