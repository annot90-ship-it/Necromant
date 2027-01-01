import React, { useState } from 'react';
import { createRoot } from 'react-dom/client';
import App from './App';
import { HorsePreview } from './HorsePreview';
import { CavalryPreview } from './CavalryPreview';
import { WingedLionPreview } from './WingedLionPreview';
import './index.css';

interface ErrorBoundaryState {
  error: Error | null;
}

class AppErrorBoundary extends React.Component<
  { children: React.ReactNode },
  ErrorBoundaryState
> {
  public state: ErrorBoundaryState = { error: null };

  public static getDerivedStateFromError(error: Error): ErrorBoundaryState {
    return { error };
  }

  public render() {
    if (this.state.error) {
      return (
        <div className="flex h-screen w-screen flex-col items-center justify-center bg-[#0b0d12] p-6 text-center text-stone-100">
          <div className="max-w-md rounded-2xl border-2 border-red-500/70 bg-[#141824] p-6 shadow-2xl">
            <h1 className="font-display text-xl font-bold text-red-400">
              Ошибка запуска
            </h1>
            <p className="mt-2 text-xs text-stone-300 break-words">
              {this.state.error.message}
            </p>
            <button
              type="button"
              onClick={() => window.location.reload()}
              className="mt-4 rounded-lg bg-amber-500 px-4 py-2 text-xs font-bold text-slate-950 hover:bg-amber-400 cursor-pointer"
            >
              Перезагрузить страницу
            </button>
          </div>
        </div>
      );
    }
    return this.props.children;
  }
}

type PreviewTab = 'launcher' | 'griffon' | 'horses' | 'cavalry' | 'game';

const RootView: React.FC = () => {
  const [tab, setTab] = useState<PreviewTab>('launcher');
  if (tab === 'game') {
    return <App />;
  }
  if (tab === 'horses') {
    return (
      <HorsePreview
        onOpenGriffon={() => setTab('griffon')}
        onOpenCavalry={() => setTab('cavalry')}
        onOpenGame={() => setTab('game')}
      />
    );
  }
  if (tab === 'cavalry') {
    return (
      <CavalryPreview
        onOpenGriffon={() => setTab('griffon')}
        onOpenHorses={() => setTab('horses')}
        onOpenGame={() => setTab('game')}
      />
    );
  }
  if (tab === 'griffon') {
    return (
      <WingedLionPreview
        onOpenHorses={() => setTab('horses')}
        onOpenCavalry={() => setTab('cavalry')}
        onOpenGame={() => setTab('game')}
      />
    );
  }
  return (
    <div className="flex h-screen w-screen flex-col items-center justify-center bg-[#0b0d12] p-5 text-stone-100">
      <div className="w-full max-w-md rounded-2xl border border-amber-500/35 bg-[#121621] p-6 shadow-xl">
        <h1 className="font-display text-2xl font-bold text-amber-300">
          Некромант — предпросмотр
        </h1>
        <p className="mt-2 text-xs leading-relaxed text-stone-300">
          Облегчённый режим запуска: 3D-сцены WebGL загружаются только по нажатию,
          чтобы не перегружать память браузера на телефоне и слабых ПК.
        </p>
        <p className="mt-2 text-[11px] leading-relaxed text-sky-300/90">
          Основная игра разрабатывается на C++ (папка src/). Изменения игрового
          движка применяются непосредственно к C++-версии.
        </p>
        <div className="mt-5 grid grid-cols-2 gap-2.5">
          <button
            type="button"
            onClick={() => setTab('game')}
            className="rounded-lg border border-emerald-500/50 bg-emerald-950/60 px-3 py-2.5 text-xs font-semibold text-emerald-200 hover:bg-emerald-900/70 cursor-pointer"
          >
            Веб-арена (3D)
          </button>
          <button
            type="button"
            onClick={() => setTab('griffon')}
            className="rounded-lg border border-amber-500/50 bg-amber-950/50 px-3 py-2.5 text-xs font-semibold text-amber-200 hover:bg-amber-900/60 cursor-pointer"
          >
            Крылатый лев
          </button>
          <button
            type="button"
            onClick={() => setTab('horses')}
            className="rounded-lg border border-slate-500/50 bg-slate-900/70 px-3 py-2.5 text-xs font-semibold text-slate-200 hover:bg-slate-800/80 cursor-pointer"
          >
            Кони
          </button>
          <button
            type="button"
            onClick={() => setTab('cavalry')}
            className="rounded-lg border border-violet-500/50 bg-violet-950/50 px-3 py-2.5 text-xs font-semibold text-violet-200 hover:bg-violet-900/60 cursor-pointer"
          >
            Кавалерия
          </button>
        </div>
      </div>
    </div>
  );
};

createRoot(document.getElementById('root')!).render(
  <AppErrorBoundary>
    <RootView />
  </AppErrorBoundary>
);
