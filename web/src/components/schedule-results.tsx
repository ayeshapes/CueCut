'use client';

import { useState } from 'react';
import type { Instance, Schedule } from '@/api';
import { CalendarView } from './calendar-view';
import { CostPanel } from './cost-panel';
import { DayView } from './day-view';
import { Stripboard } from './stripboard';
import { ViolationsPanel } from './violations-panel';

type View = 'board' | 'day' | 'calendar';
const VIEWS: readonly { id: View; label: string }[] = [
  { id: 'board', label: 'Board' },
  { id: 'day', label: 'Day' },
  { id: 'calendar', label: 'Calendar' },
];

/** A schedule in three views (board, day, calendar), with its violations and cost below. */
export function ScheduleResults({ instance, schedule }: { instance: Instance; schedule: Schedule }) {
  const [view, setView] = useState<View>('board');
  const [day, setDay] = useState(0);
  const openDay = (d: number) => {
    setDay(d);
    setView('day');
  };

  return (
    <div className="space-y-5">
      <div role="group" aria-label="View" className="flex gap-1">
        {VIEWS.map((v) => (
          <button
            key={v.id}
            type="button"
            aria-pressed={view === v.id}
            onClick={() => setView(v.id)}
            className="rounded-md border border-slate-300 px-3 py-1.5 text-sm font-medium aria-pressed:border-slate-900 aria-pressed:bg-slate-900 aria-pressed:text-white dark:border-slate-600 dark:aria-pressed:border-slate-100 dark:aria-pressed:bg-slate-100 dark:aria-pressed:text-slate-900"
          >
            {v.label}
          </button>
        ))}
      </div>

      {view === 'board' ? (
        <Stripboard schedule={schedule} locations={instance.locations} actors={instance.actors} scenes={instance.scenes} onSelectDay={openDay} />
      ) : view === 'day' ? (
        <DayView
          schedule={schedule}
          shootingDays={instance.shooting_days}
          locations={instance.locations}
          actors={instance.actors}
          scenes={instance.scenes}
          selectedDay={day}
          onSelectDay={setDay}
        />
      ) : (
        <CalendarView schedule={schedule} startDate={instance.calendar.start_date} onSelectDay={openDay} />
      )}

      <ViolationsPanel schedule={schedule} />
      <CostPanel cost={schedule.cost} />
    </div>
  );
}
