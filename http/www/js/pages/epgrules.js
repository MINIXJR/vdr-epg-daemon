// Tab "EPG-Regeln" of the settings: rules to correct the data of the events (table epgrules).
//   The list is changed here only, 'Speichern' stores it as a whole and the epgd applies it

import { state } from '../state.js';
import { get, post } from '../api.js';
import { busy, toast, toastError, dialog, confirmBox, stickyBar, saveButton } from '../ui.js';
import { icon, iconButton } from '../icons.js';
import { field, checkbox, select, segmented, chipPicker } from '../forms.js';
import { formatDateTime } from '../utils.js';
import { helpLink } from './help.js';
import tr from '../../lang/de.js';

const fields = [
   { value: 'title', label: 'Titel' },
   { value: 'shorttext', label: 'Untertitel' },
   { value: 'description', label: 'Beschreibung' }
];

const fieldLabels = Object.assign(Object.fromEntries(fields.map((f) => [f.value, f.label])),
   { genre: 'Genre', country: 'Land', year: 'Jahr', contents: 'DVB-Inhalt', rating: 'Altersfreigabe' });

// flag 'u': complete characters instead of bytes, only imported rules are without (as in the epgfixer)

const newRule = () => ({ active: true, name: '', sources: 'extern', channels: '', condfield: '', condpattern: '', condflags: '',
   field: 'title', pattern: '', flags: 'u', substitute: true, replacement: '' });

// source 'vdr': the EPG of the broadcasters, it's corrected by the epg2vdr

const sourceLabels = { extern: 'Alle externen Quellen', vdr: 'DVB (Sender)' };
const sourceOptions = Object.entries(sourceLabels).map(([value, label]) => ({ value, label }));

// 'extern' includes the single external sources

const joinSources = (list) => (list.includes('extern') ? list.filter((s) => s === 'extern' || s === 'vdr') : list).join(',');

const split = (s) => (s || '').split(',').filter(Boolean);
const fieldNames = (list) => split(list).map((f) => fieldLabels[f] || f).join(', ');
const plural = (n, one, many) => n + ' ' + (n === 1 ? one : many);
const channelName = (id) => state.channels[id]?.name || id;

// unsaved changes, kept while visiting other pages: { version, rules }

let draft = null;

window.addEventListener('beforeunload', (ev) => { if (draft) { ev.preventDefault(); ev.returnValue = ''; } });

export function epgRulesTab($body) {
   let stopped = false;

   async function build() {
      try {
         const data = await busy(get('data/epgrules'));

         if (!stopped)
            rulesList($body.empty(), data, build);
      }
      catch (e) { toastError(e); }
   }

   build();

   return () => {
      stopped = true;

      if (draft)
         toast('Die Änderungen an den EPG-Regeln sind noch nicht gespeichert', { timeout: 8000 });
   };
}

// ---------------------------------------------------------------------------

function rulesList($body, data, reload) {
   let rules = draft?.rules || data.rules;       // items without 'count' are not stored yet
   const version = draft?.version ?? data.version;
   const selected = new Set();

   const $save = saveButton(save).addClass('ch-save');
   const $discard = button('repeat', 'Verwerfen', async () => {
      if (await confirmBox('Alle nicht gespeicherten Änderungen an den EPG-Regeln verwerfen?', 'Verwerfen')) {
         draft = null;
         reload();
      }
   });
   const $count = $('<span class="dim">');
   const $list = $('<ol class="ch-list rule-list">');
   const $selection = $('<div class="toolbar">');

   $body.append(
      helpLink('optRules'),
      stickyBar($('<div class="toolbar">').append($count, $('<div class="seg seg-wrap">').append(
         button('plus', 'Neue Regel', () => ruleDialog()),
         button('search', 'Vorschau', previewDialog).attr('title', 'Änderungen an den geladenen Sendungen gegenüber den gespeicherten Regeln'),
         button('down', 'Importieren …', importDialog).attr('title', 'Regeln aus einer regexp.conf des VDR-Plugins epgfixer übernehmen'), $discard), $save)),
      $selection, $list);

   function button(ico, label, fn) {
      return $('<button type="button" class="btn">').append(icon(ico), $('<span>').text(label)).on('click', fn);
   }

   function setDirty(on) {
      draft = on ? { version, rules } : null;
      $discard.toggle(on);
      $save.prop('disabled', !on).attr('title', on ? 'Es gibt ungespeicherte Änderungen' : 'Keine Änderungen');
   }

   // the number of events isn't valid anymore

   function setActive(r, on) {
      r.active = on;
      delete r.count;
   }

   function changed() {
      setDirty(true);
      renderList();
   }

   const request = (list) => ({ version, rules: list.map(({ id, count, ...r }) => r) });

   // ------------------------------------------------------------------------
   // list

   function renderList() {
      for (const r of [...selected])
         if (!rules.includes(r)) selected.delete(r);

      const active = rules.filter((r) => r.active).length;

      $count.text(rules.length ? plural(rules.length, 'Regel', 'Regeln') + ', ' + active + ' aktiv' : '');
      $list.empty().append(rules.length ? rules.map(ruleRow)
         : $('<li class="dim">').text('Es gibt noch keine Regeln. Mit „Neue Regel“ anlegen oder aus einer regexp.conf importieren.'));
      renderSelection();
   }

   function renderSelection() {
      const list = rules.filter((r) => selected.has(r));

      $selection.empty().toggle(list.length > 0);

      if (!list.length)
         return;

      const activate = (on) => { list.forEach((r) => setActive(r, on)); changed(); };

      $selection.append($('<span>').text(list.length + ' ausgewählt'), $('<div class="seg seg-wrap">').append(
         list.length < rules.length ? button('select', 'Alle', () => { rules.forEach((r) => selected.add(r)); renderList(); }) : null,
         button('check', 'Einschalten', () => activate(true)),
         button('close', 'Ausschalten', () => activate(false)),
         button('swap', 'Verschieben …', () => moveDialog(list)),
         button('trash', 'Löschen', () => { rules = rules.filter((r) => !selected.has(r)); changed(); }),
         button('repeat', 'Auswahl aufheben', () => { selected.clear(); renderList(); })));
   }

   function ruleRow(r) {
      const $sel = $('<input type="checkbox">').prop('checked', selected.has(r)).attr({ title: 'Auswählen', 'aria-label': 'Auswählen' })
         .on('change', function () {
            this.checked ? selected.add(r) : selected.delete(r);
            renderSelection();
         });
      const active = checkbox('aktiv', r.active);
      const $li = $('<li class="ch-item rule-item">').data('item', r).toggleClass('rule-off', !r.active);

      active.$cb.on('change', function () {
         setActive(r, this.checked);
         changed();
      });

      const $def = $('<span class="rule-def">').append(document.createTextNode(fieldNames(r.field) + ' '), $('<code>').text(r.pattern),
         r.substitute ? document.createTextNode(r.replacement ? ' → ' : ' löschen') : null, r.substitute && r.replacement ? $('<code>').text(r.replacement) : null);

      const list = split(r.sources);
      const sources = list.includes('extern') && list.includes('vdr') ? ['alle Quellen'] : list.map((s) => ({ extern: 'extern', vdr: 'DVB' }[s] || s));
      const channels = split(r.channels);

      return $li.append(
         $('<span class="ch-handle">').attr('title', 'Ziehen zum Sortieren').html(icon('menu')),
         $('<label class="check">').append($sel),
         active.$el.addClass('rule-active'),
         $('<span class="rule-text">').attr('title', r.name).append($('<span class="rule-name">').text(r.name), $def).on('click', () => ruleDialog(r)),
         $('<span class="ch-tail">').append(
            r.condfield ? $('<span class="badge">').attr('title', 'Nur wenn ' + (fieldLabels[r.condfield] || r.condfield) + ' passt: ' + r.condpattern).text('Bedingung') : null,
            channels.length ? $('<span class="badge">').attr('title', channels.map(channelName).join(', ')).text(plural(channels.length, 'Kanal', 'Kanäle')) : null,
            $('<span class="badge">').text(sources.join(', ')),
            r.count === undefined ? $('<span class="badge ch-state">').text('nicht gespeichert')
               : $('<span class="dim small rule-count">').attr('title', 'Geladene Sendungen, die diese Regel ändert').text(r.active ? plural(r.count, 'Sendung', 'Sendungen') : ''),
            iconButton('edit', 'Bearbeiten').addClass('btn-flat').on('click', () => ruleDialog(r)),
            iconButton('copy', 'Kopieren').addClass('btn-flat').on('click', () => {
               const { id, count, ...copy } = r;
               ruleDialog(null, { ...copy, name: r.name + ' (Kopie)' }, rules.indexOf(r) + 1);
            }),
            iconButton('trash', 'Löschen').addClass('btn-flat').on('click', () => { rules = rules.filter((x) => x !== r); changed(); })));
   }

   // ------------------------------------------------------------------------
   // drag & drop with pointer events (mouse + touch), as at the channel list

   $list.on('pointerdown', '.ch-handle', function (ev) {
      ev.preventDefault();
      const $item = $(this).closest('li').addClass('dragging');
      let lastY = ev.clientY;

      const scroller = setInterval(() => {
         if (lastY < 110) window.scrollBy(0, -12);
         else if (lastY > window.innerHeight - 76) window.scrollBy(0, 12);
      }, 30);

      $(document).on('pointermove.ruledrag', (e) => {
         lastY = e.clientY;
         const el = document.elementFromPoint(e.clientX, e.clientY)?.closest('li');

         if (el && el !== $item[0] && el.parentNode === $list[0]) {
            const r = el.getBoundingClientRect();
            e.clientY < r.top + r.height / 2 ? $item.insertBefore(el) : $item.insertAfter(el);
         }
      }).on('pointerup.ruledrag pointercancel.ruledrag', () => {
         clearInterval(scroller);
         $(document).off('.ruledrag');
         $item.removeClass('dragging');

         const order = $list.children().toArray().map((li) => $(li).data('item'));

         if (order.some((r, i) => r !== rules[i])) {
            rules = order;
            changed();
         }
      });
   });

   function moveDialog(list) {
      const rest = rules.filter((r) => !selected.has(r));
      const $sel = select([{ value: 0, label: 'An den Anfang' }, ...rest.map((r, i) => ({ value: i + 1, label: 'Hinter „' + r.name + '“' }))], 0);

      dialog({
         title: plural(list.length, 'Regel', 'Regeln') + ' verschieben', cls: 'dlg-form',
         content: $('<div class="form">').append(field('Ziel', $sel)),
         buttons: [
            { text: tr.cancel },
            { text: 'Verschieben', primary: true, click: () => {
               rest.splice(+$sel.val(), 0, ...list);
               rules = rest;
               changed();
            } }]
      });
   }

   // ------------------------------------------------------------------------
   // rule: the one to edit, else a new one with the values of 'preset' at position 'at'

   function ruleDialog(rule = null, preset = newRule(), at = rules.length) {
      const r = rule || preset;
      const others = r.flags.replace(/[ig]/g, '');
      const condOthers = r.condfield ? r.condflags.replace(/i/g, '') : 'u';

      const text = (value, max, cls = 'mono') => $('<input class="input" autocomplete="off" autocapitalize="off" spellcheck="false">')
         .addClass(cls).attr('maxlength', max).val(value);

      const $name = text(r.name, 100, '');
      const active = checkbox('Aktiv', r.active);
      const sources = chipPicker({ options: [...sourceOptions, ...data.sources], values: split(r.sources), placeholder: 'Quelle …' });
      const channels = chipPicker({
         options: state.channelOrder.map((id) => ({ value: id, label: channelName(id) })), values: split(r.channels), placeholder: 'alle Kanäle'
      });

      // text can be replaced in several fields, the named groups are taken from one

      const checks = fields.map((f) => ({ ...f, ...checkbox(f.label, split(r.field).includes(f.value)) }));
      const checkedFields = () => checks.filter((c) => c.$cb.prop('checked')).map((c) => c.value);
      const $fields = $('<div class="field">').append($('<span class="field-label">').text('Felder'),
         $('<div class="rule-checks">').append(checks.map((c) => c.$el)));
      const $field = select(fields, split(r.field)[0]);
      const $fieldRow = field('Feld', $field);
      const $pattern = text(r.pattern, 1000);
      const $replacement = text(r.replacement, 1000);
      const ignoreCase = checkbox('Groß-/Kleinschreibung ignorieren', r.flags.includes('i'));
      const all = checkbox('Alle Treffer ersetzen', r.flags.includes('g'));
      const $replaceRow = field('Ersatztext (leer = Treffer löschen)', $replacement);
      const mode = segmented([{ value: 's', label: 'Text ersetzen' }, { value: 'm', label: 'Benannte Gruppen übernehmen' }], r.substitute ? 's' : 'm', changeMode);

      const $condField = select([{ value: '', label: 'keine' }, ...fields], r.condfield).on('change', showCond);
      const $condPattern = text(r.condpattern, 1000);
      const condIgnoreCase = checkbox('Groß-/Kleinschreibung ignorieren', r.condflags.includes('i'));
      const $condRows = $('<div class="form">').append(field('Muster (regulärer Ausdruck)', $condPattern), condIgnoreCase.$el);

      const $preview = $('<div class="rule-preview">');

      let shown = null;

      function changeMode(m) {
         if (m === shown)              // clicked again
            return;

         if (m === 's')
            checks.forEach((c) => c.$cb.prop('checked', c.value === $field.val()));
         else
            $field.val(checkedFields()[0] || fields[0].value);

         showMode(m);
      }

      function showMode(m) {
         shown = m;
         $fields.toggle(m === 's');
         $fieldRow.toggle(m === 'm');
         $replaceRow.toggle(m === 's');
         all.$el.toggle(m === 's');
      }

      function showCond() { $condRows.toggle(!!$condField.val()); }

      // a text which isn't one of the suggestions is not taken by the picker

      function openInput() {
         const text = $dlg.find('.chip-input').toArray().map((el) => el.value.trim()).find(Boolean);

         if (text)
            toast('„' + text + '“ ist keine bekannte Quelle und kein bekannter Kanal, bitte aus der Liste wählen oder leeren', { error: true });

         return !!text;
      }

      function read() {
         const substitute = mode.get() === 's';
         const cond = $condField.val();

         return {
            active: active.$cb.prop('checked'), name: $name.val().trim(), sources: joinSources(sources.get()), channels: channels.get().join(','),
            condfield: cond, condpattern: cond ? $condPattern.val() : '', condflags: cond ? (condIgnoreCase.$cb.prop('checked') ? 'i' : '') + condOthers : '',
            field: substitute ? checkedFields().join(',') : $field.val(), pattern: $pattern.val(),
            flags: (ignoreCase.$cb.prop('checked') ? 'i' : '') + (substitute && all.$cb.prop('checked') ? 'g' : '') + others,
            substitute, replacement: substitute ? $replacement.val() : ''
         };
      }

      function listWith(n) {
         const list = rules.slice();
         rule ? list.splice(list.indexOf(rule), 1, n) : list.splice(at, 0, n);
         return list;
      }

      showMode(mode.get());
      showCond();

      const $dlg = dialog({
         title: rule ? 'EPG-Regel bearbeiten' : 'Neue EPG-Regel', cls: 'dlg-wide dlg-form rule-dlg',
         content: $('<div class="form">').append(
            field('Name', $name), active.$el,
            $('<fieldset>').append($('<legend>').text('Änderung'),
               mode.$el, $fields, $fieldRow, field('Muster (regulärer Ausdruck)', $pattern), $replaceRow,
               $('<div class="rule-checks">').append(ignoreCase.$el, all.$el)),
            $('<fieldset>').append($('<legend>').text('Bedingung'), field('Nur wenn dieses Feld passt', $condField), $condRows),
            $('<fieldset>').append($('<legend>').text('Gilt für'),
               $('<div class="field">').append($('<span class="field-label">').text('Quellen'), sources.$el),
               $('<div class="field">').append($('<span class="field-label">').text('Kanäle (leer = alle)'), channels.$el)),
            helpLink('optRules', 'Hilfe zu den Regeln'),
            $preview),
         buttons: [
            { text: tr.cancel },
            { text: 'Vorschau', click: () => { preview(); return false; } },
            { text: tr.apply, primary: true, click: () => { take(); return false; } }]
      });

      // the preview shows an inactive rule as if it is active

      async function preview() {
         if (openInput())
            return;

         const n = read();

         try { showPreview($preview, await busy(post('data/check-epgrules', request(listWith({ ...n, name: n.name || 'Neue Regel', active: true }))))); }
         catch (e) { $preview.empty(); toastError(e); return; }

         $preview[0].scrollIntoView({ block: 'nearest' });
      }

      // checked by the server right now, not first with the save of the whole list

      async function take() {
         if (openInput())
            return;

         const n = read();
         const $buttons = $dlg.find('.dlg-foot .btn').prop('disabled', true);

         try { await busy(post('data/check-epgrules', { ...request([n]), validate: true })); }
         catch (e) { return toastError(e); }
         finally { $buttons.prop('disabled', false); }

         if (!$dlg[0].open)            // closed in the meantime
            return;

         if (rule) {
            Object.assign(rule, n);
            delete rule.count;
         }
         else
            rules = listWith(n);

         changed();
         $dlg[0].close();
      }
   }

   // ------------------------------------------------------------------------
   // preview

   function showPreview($el, res) {
      $el.empty().append(
         $('<p>').append($('<b>').text(res.changed ? plural(res.changed, 'Sendung wird', 'Sendungen werden') + ' geändert' : 'Keine Sendung wird geändert'),
            $('<span class="dim">').text(' (von ' + res.events + ', gegenüber den gespeicherten Regeln)')),
         res.timers ? $('<p>').text(plural(res.timers, 'geplanter Timer', 'geplante Timer') + ' dieser Sendungen. Die Timer bleiben bestehen, ihr Aufnahmename kann sich ändern.') : null,
         res.warnings.map((w) => $('<p class="rule-line-error">').text(w)),
         res.examples.map((e) => $('<div class="rule-example">').append(
            $('<span class="rule-ev">').text([channelName(e.channel), formatDateTime(e.starttime), fieldLabels[e.field] || e.field, e.field === 'title' ? '' : e.title].filter(Boolean).join(' · ')),
            $('<span class="rule-before">').text(e.before || '(leer)'),
            $('<span class="rule-after">').text(e.after || '(leer)'))),
         res.examples.length >= 100 ? $('<p class="dim small">').text('Angezeigt werden die ersten 100 Änderungen.') : null);
   }

   async function previewDialog() {
      try {
         const res = await busy(post('data/check-epgrules', request(rules)));
         const $el = $('<div class="rule-preview">');

         showPreview($el, res);
         dialog({ title: 'Vorschau', cls: 'dlg-wide', content: $el, buttons: [{ text: tr.close, primary: true }] });
      }
      catch (e) { toastError(e); }
   }

   // ------------------------------------------------------------------------
   // import

   function importDialog() {
      const $text = $('<textarea class="input mono" rows="10" spellcheck="false" placeholder="Inhalt der regexp.conf hier einfügen …">');
      const $file = $('<input type="file" accept=".conf,.txt,text/plain">').on('change', async function () {
         if (this.files[0]) {
            $text.val(await this.files[0].text());
            check();
         }
      });
      const sources = chipPicker({ options: [...sourceOptions, ...data.sources], values: ['extern', 'vdr'], placeholder: 'Quelle …' });
      const $result = $('<div>');
      let found = null;

      $text.on('input', () => { found = null; $result.empty(); });

      async function check() {
         try {
            const { lines } = await busy(post('data/import-epgrules', { text: $text.val() }));

            found = lines.filter((l) => l.ok).map((l) => l.rule);

            $result.empty().append(
               $('<p>').text(plural(found.length, 'Regel', 'Regeln') + ' erkannt' + (found.length < lines.length ? ', ' + plural(lines.length - found.length, 'Zeile', 'Zeilen') + ' nicht verwendbar' : '')),
               lines.map((l) => $('<div class="rule-line">').append(
                  $('<div>').text(l.ok ? l.rule.name : 'Zeile ' + l.line),
                  $('<div class="mono dim">').text(l.text),
                  l.ok ? null : $('<div class="rule-line-error">').text(l.error))));
         }
         catch (e) { toastError(e); }
      }

      dialog({
         title: 'Regeln importieren', cls: 'dlg-wide dlg-form rule-dlg',
         content: $('<div class="form">').append(
            $('<p class="dim small">').text('Die Regeln kommen ausgeschaltet ans Ende der Liste. Danach die gewünschten einschalten, die Vorschau ansehen und speichern.'),
            field('Datei', $file), field('oder Text', $text),
            $('<div class="field">').append($('<span class="field-label">').text('Quellen'), sources.$el), $result),
         buttons: [
            { text: tr.cancel },
            { text: 'Prüfen', click: () => { check(); return false; } },
            { text: tr.apply, primary: true, click: () => {
               if (!found) {
                  check();
                  return false;
               }

               if (!sources.get().length) {
                  toast('Bitte mindestens eine Quelle wählen', { error: true });
                  return false;
               }

               if (!found.length) {
                  toast('Keine verwendbare Regel', { error: true });
                  return false;
               }

               rules = rules.concat(found.map(({ id, ...r }) => ({ ...r, sources: joinSources(sources.get()) })));
               changed();
               toast(plural(found.length, 'Regel', 'Regeln') + ' übernommen – noch nicht gespeichert');
            } }]
      });
   }

   // ------------------------------------------------------------------------

   async function save() {
      $body.prop('inert', true);          // no changes until it's stored

      try {
         const res = await busy(post('data/save-epgrules', request(rules)));

         setDirty(false);
         toast(res.triggered ? tr.dataSaved + ', der epgd wendet die Regeln jetzt auf die geladenen Sendungen an'
            : tr.dataSaved + ', der epgd ist nicht erreichbar und wendet die Regeln mit seinem nächsten Start an', { timeout: 8000 });
         await reload();
      }
      catch (e) {
         if (e.status === 409 && await confirmBox(e.message + '. Deine ungespeicherten Änderungen gehen dabei verloren. Jetzt neu laden?', 'Speichern nicht möglich'))
            draft = null;
         else
            return toastError(e);

         await reload();
      }
      finally { $body.prop('inert', false); }
   }

   setDirty(!!draft);
   renderList();
}
