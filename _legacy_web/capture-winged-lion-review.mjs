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

    // Пять настоящих кадров боковой анимации, чтобы было видно движение всадника и крыльев.
    await page.getByRole('button', { name: 'Сбоку', exact: true }).click();
    await page.getByRole('button', { name: 'Скрыть панель', exact: true }).click();
    for (let frame = 0; frame < 5; frame++) {
      await page.waitForTimeout(420);
      const file = path.join(outDir, `Winged_Lion_Rider_${state.id}_side_${frame}.png`);
      await page.screenshot({ path: file, fullPage: false });
      console.log('SCREENSHOT', file);
    }
    await page.getByRole('button', { name: 'Показать панель', exact: true }).click();

    // Дополнительные статические ракурсы для контроля общей посадки.
    await page.getByRole('button', { name: '3/4 Герой', exact: true }).click();
    await page.getByRole('button', { name: 'Скрыть панель', exact: true }).click();
    await page.waitForTimeout(1000);
    const hero = path.join(outDir, `Winged_Lion_Rider_${state.id}_hero.png`);
    await page.screenshot({ path: hero, fullPage: false });
    console.log('SCREENSHOT', hero);
    await page.getByRole('button', { name: 'Показать панель', exact: true }).click();

    await page.getByRole('button', { name: 'Спереди', exact: true }).click();
    await page.getByRole('button', { name: 'Скрыть панель', exact: true }).click();
    await page.waitForTimeout(1000);
    const front = path.join(outDir, `Winged_Lion_Rider_${state.id}_front.png`);
    await page.screenshot({ path: front, fullPage: false });
    console.log('SCREENSHOT', front);
    await page.getByRole('button', { name: 'Показать панель', exact: true }).click();
  }
} finally {
  await browser.close();
}
