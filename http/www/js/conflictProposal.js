// Proposals to solve a timer conflict by moving one of its timers to another VDR
//   (proposal / options of data/timerconflicts), used by the overview and the timer list

import { busy, toastError } from './ui.js';
import { moveTimer } from './data.js';
import { icon } from './icons.js';
import { hasRight, rights } from './state.js';
import tr from '../lang/de.js';

const trt = tr.pages.timerList;

// name of a timer like the conflict list of the timer page: its file, '~' as ' / '

export const timerName = (t) => (t?.file || '').replace(/~/g, ' / ') || '–';

// '<timer name> → <VDR>[ (wird geweckt)]'

function optionText(c, o) {
   return timerName(c.timers.find((t) => t.id === o.id)) + ' → ' + (o.vdrname || o.vdruuid) + (o.wakeup ? ' (' + trt.woken + ')' : '');
}

// why the option can't be used, '' if it can

function reasonText(o) {
   if (o.reason === 'conflict')
      return trt.reasons.conflict.replace('$timers$', (o.conflicting || []).map(timerName).join(', '));

   if (o.reason)
      return trt.reasons[o.reason] || o.reason;

   return o.fits && !o.solves ? trt.reasons.notSolving : '';
}

const usable = (o) => o.fits && o.solves && o.reason !== 'running';

function moveButton(o) {
   return $('<button type="button" class="btn btn-sm">').append(icon('swap'), $('<span>').text(trt.move))
      .on('click', async (ev) => {
         ev.stopPropagation();
         $(ev.currentTarget).prop('disabled', true);

         try { await busy(moveTimer(o.id, o.vdruuid)); }
         catch (e) { toastError(e); $(ev.currentTarget).prop('disabled', false); }
      });
}

// the move button if the option can be used (nothing without the right to edit timers), else why not

const action = (o) => usable(o) ? (hasRight(rights.timerEdit) ? moveButton(o) : null) : $('<span class="dim">').text(reasonText(o));

function optionRow(c, o) {
   return $('<li class="cp-opt">').append($('<span class="cp-text">').text(optionText(c, o)), action(o));
}

// 'Kein Tuner für Live-TV frei' for a conflict of the live tuner, else null

export function liveTunerNote(c) {
   return c.kind === 'livetuner' ? $('<div class="small state-E cp-live">').text(trt.liveTuner) : null;
}

// '<timer name> wird nach <VDR> verschoben'

const movingText = (c, m) => trt.moving.replace('$timer$', () => timerName(c.timers.find((t) => t.id === m.id)))
   .replace('$vdr$', () => m.vdrname || m.vdruuid);

// proposal line (or the pending moves which solve it) and the other options (collapsed) of the conflict 'c'

export function conflictProposal(c) {
   const options = c.options || [];
   const proposed = c.proposal >= 0 ? options[c.proposal] : null;
   const others = options.filter((o) => o !== proposed);
   const $c = $('<div class="cp small">').on('click', (ev) => ev.stopPropagation());

   if (c.moving?.length)
      $c.append(c.moving.map((m) => $('<div class="cp-line">').text(movingText(c, m))));
   else if (proposed)
      $c.append($('<div class="cp-line">').append(
         $('<span class="cp-text">').append($('<b>').text(trt.proposal + ': '), document.createTextNode(optionText(c, proposed))),
         action(proposed)));
   else
      $c.append($('<div class="cp-line dim">').text(trt.noProposal));

   if (others.length)
      $c.append($('<details class="cp-more">').append(
         $('<summary>').text(trt.moreOptions + ' (' + others.length + ')'),
         $('<ul class="cp-opts">').append(others.map((o) => optionRow(c, o)))));

   return $c;
}
