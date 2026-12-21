// Proposals to solve a timer conflict by moving one of its timers to another VDR
//   (proposal / options of data/timerconflicts), used by the overview and the timer list

import { busy, toastError } from './ui.js';
import { moveTimer } from './data.js';
import { icon } from './icons.js';
import tr from '../lang/de.js';

const trt = tr.pages.timerList;

// title of a timer of the conflict: titleOf(id) of the page, else the file of the conflict data

function timerTitle(c, id, titleOf, timer) {
   const ct = timer || c.timers.find((t) => t.id === id);
   return titleOf?.(id) || (ct?.file || '').replace(/~/g, ' / ') || '–';
}

// '<title> → <VDR>[ (wird geweckt)]'

function optionText(c, o, titleOf) {
   return timerTitle(c, o.id, titleOf) + ' → ' + (o.vdrname || o.vdruuid) + (o.wakeup ? ' (' + trt.woken + ')' : '');
}

// why the option can't be used, '' if it can

function reasonText(c, o, titleOf) {
   if (o.reason === 'conflict')
      return trt.reasons.conflict.replace('$timers$', (o.conflicting || []).map((t) => timerTitle(c, t.id, titleOf, t)).join(', '));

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

function optionRow(c, o, titleOf) {
   const reason = usable(o) ? '' : reasonText(c, o, titleOf);

   return $('<li class="cp-opt">').append(
      $('<span class="cp-text">').text(optionText(c, o, titleOf)),
      usable(o) ? moveButton(o) : $('<span class="dim">').text(reason));
}

// 'Kein Tuner für Live-TV frei' for a conflict of the live tuner, else null

export function liveTunerNote(c) {
   return c.kind === 'livetuner' ? $('<div class="small state-E cp-live">').text(trt.liveTuner) : null;
}

// proposal line and the other options (collapsed) of the conflict 'c'
//   titleOf(id): title of a timer known by the page (optional)

export function conflictProposal(c, titleOf) {
   const options = c.options || [];
   const proposed = c.proposal >= 0 ? options[c.proposal] : null;
   const others = options.filter((o) => o !== proposed);
   const $c = $('<div class="cp small">').on('click', (ev) => ev.stopPropagation());

   if (proposed)
      $c.append($('<div class="cp-line">').append(
         $('<span class="cp-text">').append($('<b>').text(trt.proposal + ': '), document.createTextNode(optionText(c, proposed, titleOf))),
         usable(proposed) ? moveButton(proposed) : null));
   else
      $c.append($('<div class="cp-line dim">').text(trt.noProposal));

   if (others.length)
      $c.append($('<details class="cp-more">').append(
         $('<summary>').text(trt.moreOptions + ' (' + others.length + ')'),
         $('<ul class="cp-opts">').append(others.map((o) => optionRow(c, o, titleOf)))));

   return $c;
}
