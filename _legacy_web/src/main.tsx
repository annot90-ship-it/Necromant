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

type PreviewTab = 'griffon' | 'horses' | 'cavalry' | 'game';

const RootView: React.FC = () => {
  const [tab, setTab] = useState<PreviewTab>('griffon');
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
  return (
    <WingedLionPreview
      onOpenHorses={() => setTab('horses')}
      onOpenCavalry={() => setTab('cavalry')}
      onOpenGame={() => setTab('game')}
    />
  );
};

createRoot(document.getElementById('root')!).render(
  <AppErrorBoundary>
    <RootView />
  </AppErrorBoundary>
);
