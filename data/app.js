const $ = (selector) => document.querySelector(selector);
const sectionNames = ["Maternelle", "Primaire", "Secondaire"];
const weekdayNames = ["Lun", "Mar", "Mer", "Jeu", "Ven", "Sam", "Dim"];
const weekdayNamesLong = ["Lundi", "Mardi", "Mercredi", "Jeudi", "Vendredi", "Samedi", "Dimanche"];
let limits = {
  events: 96,
  modes: 24,
  exceptions: 64,
  labelCharacters: 24,
  modeIdCharacters: 19,
  planningBytes: 32768,
  passwordMinLength: 8,
  passwordMaxLength: 64,
  modeDurationDays: 7
};
const monthNames = [
  "janvier", "février", "mars", "avril", "mai", "juin",
  "juillet", "août", "septembre", "octobre", "novembre", "décembre"
];

let token = sessionStorage.getItem("authToken") || "";
let planning = { events: [], exceptions: [] };
let scheduleData = { scheduleModes: [], dayModes: [] };
let activeModes = [];
let journalEntries = [];
let hasUnsavedChanges = false;
let forcedPasswordChange = false;
let statusRefreshTimer = 0;
let statusRefreshBusy = false;
let lastStatusError = "";
const selectedModeBySection = {};
let editingModeId = ["", "", ""];
let calendarCursor = new Date(new Date().getFullYear(), new Date().getMonth(), 1);
let calendarLastClickedDate = null;

function setAuthenticated(visible) {
  $("#auth").hidden = visible;
  $("#app").hidden = !visible;
  $("#logout").hidden = !visible;
}

function showLogin(message = "") {
  stopStatusRefresh();
  forcedPasswordChange = false;
  setAuthenticated(false);
  $("#loginForm").hidden = false;
  $("#changePasswordForm").hidden = true;
  $("#authHelp").textContent = message;
  $("#loginError").textContent = "";
  $("#loginPassword").value = "";
  $("#loginPassword").focus();
}

function showPasswordChange() {
  setAuthenticated(false);
  $("#loginForm").hidden = true;
  $("#changePasswordForm").hidden = false;
  $("#passwordError").textContent = "";
  $("#currentPassword").focus();
}

function toast(message) {
  const element = $("#toast");
  element.textContent = message;
  element.classList.add("show");
  setTimeout(() => element.classList.remove("show"), 2600);
}

function updateEditorMeta() {
  const status = $("#scheduleEditorStatus");
  if (status) {
    status.textContent = hasUnsavedChanges
      ? "Modifications non enregistrées"
      : "Planning enregistré";
    status.classList.toggle("is-dirty", hasUnsavedChanges);
  }
  const quotas = $("#scheduleQuotas");
  if (quotas) {
    quotas.textContent =
      `Sonneries ${planning.events.length}/${limits.events} · Modes ${scheduleData.scheduleModes.length}/${limits.modes} · Exceptions ${planning.exceptions.length}/${limits.exceptions}`;
  }
}

function applyClientLimits() {
  for (const id of ["loginPassword", "currentPassword",
    "settingsCurrentPassword"]) {
    $(`#${id}`).maxLength = limits.passwordMaxLength;
  }
  for (const id of ["newPassword", "confirmPassword",
    "settingsNewPassword", "settingsConfirmPassword"]) {
    $(`#${id}`).minLength = limits.passwordMinLength;
    $(`#${id}`).maxLength = limits.passwordMaxLength;
  }
  const passwordHint = $("#settingsNewPassword")?.closest("label");
  if (passwordHint) {
    passwordHint.firstChild.textContent =
      `Nouveau mot de passe (${limits.passwordMinLength} à ${limits.passwordMaxLength} caractères)`;
  }
  $("#modeDurationWeek").textContent =
    `${limits.modeDurationDays} jours`;
}

function markUnsaved() {
  hasUnsavedChanges = true;
  updateEditorMeta();
}

function isRecord(value) {
  return value !== null && typeof value === "object" && !Array.isArray(value);
}

function isIntegerInRange(value, minimum, maximum) {
  return Number.isInteger(value) && value >= minimum && value <= maximum;
}

function validateImportedPlanning(value) {
  if (!isRecord(value) || !Array.isArray(value.events) ||
    !Array.isArray(value.exceptions) || !Array.isArray(value.scheduleModes) ||
    !Array.isArray(value.dayModes) || value.events.length > limits.events ||
    value.exceptions.length > limits.exceptions ||
    value.scheduleModes.length > limits.modes ||
    value.dayModes.length > 21) {
    return false;
  }
  const validEvents = value.events.every((item) =>
    isRecord(item) && typeof item.enabled === "boolean" &&
    isIntegerInRange(item.section, 0, 2) &&
    isIntegerInRange(item.days, 0, 127) &&
    typeof item.time === "string" &&
    (item.label === undefined || typeof item.label === "string") &&
    typeof item.modeId === "string" &&
    (item.pattern === undefined || isIntegerInRange(item.pattern, 0, 2)));
  const validExceptions = value.exceptions.every((item) =>
    isRecord(item) && typeof item.enabled === "boolean" &&
    (item.section === 255 || isIntegerInRange(item.section, 0, 2)) &&
    typeof item.date === "string" && typeof item.modeId === "string" &&
    typeof item.silent === "boolean");
  const validModes = value.scheduleModes.every((item) =>
    isRecord(item) && isIntegerInRange(item.section, 0, 2) &&
    typeof item.id === "string" && typeof item.name === "string");
  const validDayModes = value.dayModes.every((item) =>
    isRecord(item) && isIntegerInRange(item.section, 0, 2) &&
    isIntegerInRange(item.weekday, 0, 6) &&
    typeof item.modeId === "string");
  return validEvents && validExceptions && validModes && validDayModes;
}

function headers() {
  const result = { "Content-Type": "application/json" };
  if (token) result["X-Auth-Token"] = token;
  return result;
}

async function api(path, options = {}) {
  const response = await fetch(path, { ...options, headers: headers() });
  const data = await response.json().catch(() => ({}));
  if (response.status === 401 && path !== "/api/auth/login" &&
    !(path === "/api/auth/change-password" && forcedPasswordChange)) {
    token = "";
    sessionStorage.removeItem("authToken");
    showLogin("Votre session a expiré. Connectez-vous de nouveau.");
  }
  if (!response.ok) throw new Error(data.error || "Erreur du serveur");
  return data;
}

async function postJson(path, payload) {
  const response = await fetch(path, {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(payload)
  });
  const data = await response.json().catch(() => ({}));
  if (!response.ok) throw new Error(data.error || "Erreur du serveur");
  return data;
}

function escapeHtml(value) {
  return String(value).replace(/[&<>"']/g, (character) => ({
    "&": "&amp;", "<": "&lt;", ">": "&gt;", "\"": "&quot;", "'": "&#39;"
  })[character]);
}

function formatRtcLocalEpoch(epoch) {
  return new Date(Number(epoch) * 1000).toLocaleString("fr-FR", {
    timeZone: "UTC"
  });
}

function formatRtcLocalDateTime(value) {
  const match = /^(\d{4})-(\d{2})-(\d{2})T(\d{2}):(\d{2})(?::(\d{2}))?$/.exec(value || "");
  if (!match) return "Heure indisponible";
  const localAsUtc = new Date(Date.UTC(
    Number(match[1]), Number(match[2]) - 1, Number(match[3]),
    Number(match[4]), Number(match[5]), Number(match[6] || 0)
  ));
  return localAsUtc.toLocaleString("fr-FR", { timeZone: "UTC" });
}

function modesForSection(section) {
  return scheduleData.scheduleModes.filter((mode) => mode.section === section);
}

function currentEditingMode(section) {
  let mode = modesForSection(section).find((item) =>
    item.id === editingModeId[section]);
  if (!mode) {
    mode = modesForSection(section)[0];
    editingModeId[section] = mode?.id || "";
  }
  return mode;
}

function modeOptions(section, selectedId) {
  return modesForSection(section).map((mode) =>
    `<option value="${escapeHtml(mode.id)}" ${mode.id === selectedId ? "selected" : ""}>${escapeHtml(mode.name)}</option>`
  ).join("");
}

function eventRow(event, index, modeId) {
  const days = Number(event.days ?? 127);
  return `<article class="event-row" data-event-index="${index}" data-mode-id="${escapeHtml(modeId)}">
    <label class="event-enabled"><input data-field="enabled" type="checkbox" ${event.enabled ? "checked" : ""}> Actif</label>
    <label>Heure<input data-field="time" type="time" value="${escapeHtml(event.time || "23:00")}" required></label>
    <label class="event-label">Nom de la sonnerie
      <input data-field="label" type="text" maxlength="${limits.labelCharacters}" value="${escapeHtml(event.label || "")}" placeholder="Ex. Récréation">
    </label>
    <label>Motif<select data-field="pattern">
      <option value="0" ${Number(event.pattern) === 0 ? "selected" : ""}>Longue</option>
      <option value="1" ${Number(event.pattern) === 1 ? "selected" : ""}>Courte</option>
      <option value="2" ${Number(event.pattern) === 2 ? "selected" : ""}>Double</option>
    </select></label>
    <label>Mode horaire<select data-field="modeId">
      ${modeOptions(Number(event.section), event.modeId)}
    </select></label>
    <button class="remove" data-action="remove-event" type="button">Supprimer</button>
    <fieldset class="event-days"><legend>Jours</legend>${weekdayNames.map((day, weekday) =>
    `<label title="${weekdayNamesLong[weekday]}"><input data-field="day" type="checkbox" value="${weekday}" ${days & (1 << weekday) ? "checked" : ""}>${day}</label>`
  ).join("")}</fieldset>
  </article>`;
}

function renderModeEditor(section) {
  const modes = modesForSection(section);
  const selectedMode = currentEditingMode(section);
  if (!selectedMode) {
    return `<p class="empty-state">Aucun mode horaire. Créez-en un pour définir ses sonneries.</p>`;
  }
  const events = planning.events
    .map((event, index) => ({ event, index }))
    .filter(({ event }) =>
      Number(event.section) === section && event.modeId === selectedMode.id)
    .sort((left, right) => left.event.time.localeCompare(right.event.time));
  const assignments = weekdayNamesLong.map((day, weekday) => {
    const assigned = scheduleData.dayModes.find((item) =>
      item.section === section && item.weekday === weekday);
    return `<label>${day}<select data-action="assign-day" data-section="${section}" data-weekday="${weekday}">
      ${modeOptions(section, assigned?.modeId || modes[0].id)}
    </select></label>`;
  }).join("");
  return `<div class="mode-customizer">
    <div class="mode-select-row">
      <label>Mode à personnaliser
        <select data-action="select-mode" data-section="${section}">
          ${modeOptions(section, selectedMode.id)}
        </select>
      </label>
      <button class="secondary" data-action="duplicate-mode" data-section="${section}" type="button">Dupliquer</button>
      <button class="remove" data-action="delete-mode" data-section="${section}" type="button">Supprimer</button>
    </div>
    <label>Nom du mode
      <input data-action="rename-mode" data-section="${section}" data-mode-id="${escapeHtml(selectedMode.id)}"
             maxlength="${limits.labelCharacters}" value="${escapeHtml(selectedMode.name)}">
    </label>
    <div class="week-editor"><h4>Utiliser ce mode par défaut selon le jour</h4>
      <div class="weekday-assignments">${assignments}</div>
    </div>
    <div class="mode-events">
      <h4>Sonneries du mode ${escapeHtml(selectedMode.name)}  <span class="event-count">${events.length}</span></h4>
      <div class="event-list">${events.length
      ? events.map(({ event, index }) => eventRow(event, index, selectedMode.id)).join("")
      : `<p class="empty-state">Aucune sonnerie définie dans ce mode.</p>`}
      </div>
      <button class="secondary" data-action="add-event" data-section="${section}" type="button">Ajouter une sonnerie au mode ${escapeHtml(selectedMode.name)}</button>
    </div>
  </div>`;
}

function renderModesEditor() {
  const container = $("#scheduleModeGroups");
  container.replaceChildren();
  sectionNames.forEach((sectionName, section) => {
    const group = document.createElement("details");
    group.className = "schedule-mode-section";
    group.open = section === 0;
    group.innerHTML = `<summary>${sectionName}
        <span class="event-count">${modesForSection(section).length} mode(s)</span>
      </summary>
      <div class="mode-editor-content">${renderModeEditor(section)}</div>
      <button class="secondary add-schedule-mode" data-action="add-mode" data-section="${section}" type="button">
        Créer un mode pour ${sectionName}
      </button>`;
    container.append(group);
  });
  renderExceptions();
  updateEditorMeta();
}

function exceptionModesForSection(section) {
  let modes = modesForSection(section === 255 ? 0 : section);
  if (section === 255) {
    modes = modes.filter((mode) =>
      sectionNames.every((_, index) =>
        modesForSection(index).some((candidate) => candidate.id === mode.id)));
  }
  return modes;
}

function exceptionModeOptions(section, selectedId) {
  return exceptionModesForSection(section).map((mode) =>
    `<option value="${escapeHtml(mode.id)}" ${mode.id === selectedId ? "selected" : ""}>${escapeHtml(mode.name)}</option>`
  ).join("");
}

function formatIsoDate(date) {
  return `${date.getFullYear()}-${String(date.getMonth() + 1).padStart(2, "0")}-${String(date.getDate()).padStart(2, "0")}`;
}

function parseIsoDate(dateText) {
  const parts = (dateText || "").split("-").map(Number);
  if (parts.length !== 3 || parts.some(Number.isNaN)) return null;
  return new Date(parts[0], parts[1] - 1, parts[2]);
}

function sortExceptions() {
  planning.exceptions.sort((a, b) =>
    (a.date || "").localeCompare(b.date || "") ||
    Number(a.section ?? 255) - Number(b.section ?? 255));
}

function syncCalendarModeOptions() {
  const sectionSelect = $("#calendarSection");
  const actionSelect = $("#calendarAction");
  const modeField = $("#calendarModeField");
  const modeSelect = $("#calendarModeId");
  if (!sectionSelect || !actionSelect || !modeField || !modeSelect) return;
  const isModeAction = actionSelect.value === "mode";
  modeField.hidden = !isModeAction;
  const section = Number(sectionSelect.value);
  const current = modeSelect.value;
  const modes = exceptionModesForSection(section);
  modeSelect.innerHTML = modes.map((mode) =>
    `<option value="${escapeHtml(mode.id)}">${escapeHtml(mode.name)}</option>`
  ).join("");
  if (modes.some((mode) => mode.id === current)) modeSelect.value = current;
}

function calendarBadgeLabel(exception) {
  const section = Number(exception.section ?? 255);
  const prefix = section === 255 ? "" : ` (${sectionNames[section][0]})`;
  if (!exception.enabled) return `Inactif${prefix}`;
  if (exception.silent) return `OFF${prefix}`;
  const modeSection = section === 255 ? 0 : section;
  const mode = modesForSection(modeSection).find((item) => item.id === exception.modeId);
  return `${mode ? mode.name : exception.modeId}${prefix}`;
}

function renderExceptionCalendar() {
  const grid = $("#exceptionCalendarGrid");
  const label = $("#calendarMonthLabel");
  if (!grid || !label) return;
  const year = calendarCursor.getFullYear();
  const month = calendarCursor.getMonth();
  label.textContent = `${monthNames[month]} ${year}`;

  const firstOfMonth = new Date(year, month, 1);
  const mondayOffset = (firstOfMonth.getDay() + 6) % 7;
  const gridStart = new Date(year, month, 1 - mondayOffset);
  const todayIso = formatIsoDate(new Date());
  const selectedSection = Number($("#calendarSection")?.value ?? 255);

  const cells = [];
  for (let offset = 0; offset < 42; offset++) {
    const cellDate = new Date(gridStart.getFullYear(), gridStart.getMonth(), gridStart.getDate() + offset);
    const iso = formatIsoDate(cellDate);
    const isOutside = cellDate.getMonth() !== month;
    const dow = cellDate.getDay();
    const isWeekend = dow === 0 || dow === 6;
    const matches = planning.exceptions.filter((item) => item.date === iso);
    const primary = matches.find((item) => Number(item.section ?? 255) === selectedSection)
      || matches.find((item) => Number(item.section ?? 255) === 255)
      || matches[0];

    const classes = ["calendar-day"];
    if (isOutside) classes.push("is-outside");
    if (isWeekend) classes.push("is-weekend");
    if (iso === todayIso) classes.push("is-today");
    if (primary) {
      if (!primary.enabled) classes.push("is-disabled");
      else if (primary.silent) classes.push("is-off");
      else classes.push("is-mode");
    }
    const badge = primary
      ? `<span class="calendar-day-badge">${escapeHtml(calendarBadgeLabel(primary))}${matches.length > 1 ? ` +${matches.length - 1}` : ""}</span>`
      : "";
    cells.push(`<button class="${classes.join(" ")}" type="button" data-calendar-date="${iso}" title="${iso}">
      <span class="calendar-day-num">${cellDate.getDate()}</span>${badge}
    </button>`);
  }
  grid.innerHTML = cells.join("");
}

function setCalendarException(dateIso, section, silent, modeId, toggleIfSame) {
  const existingIndex = planning.exceptions.findIndex((item) =>
    item.date === dateIso && Number(item.section ?? 255) === section);
  if (existingIndex >= 0) {
    const existing = planning.exceptions[existingIndex];
    const sameAction = existing.enabled && existing.silent === silent &&
      (silent || existing.modeId === modeId);
    if (toggleIfSame && sameAction) {
      planning.exceptions.splice(existingIndex, 1);
      return true;
    }
    existing.enabled = true;
    existing.silent = silent;
    existing.modeId = silent ? "normal" : modeId;
    return true;
  }
  if (section !== 255 && planning.exceptions.some((item) =>
    item.enabled && item.date === dateIso && Number(item.section ?? 255) === 255)) {
    toast("Une exception « Toute l'école » existe déjà à cette date.");
    return false;
  }
  if (section === 255) {
    for (let i = planning.exceptions.length - 1; i >= 0; i--) {
      if (planning.exceptions[i].date === dateIso) {
        planning.exceptions.splice(i, 1);
      }
    }
  }
  if (planning.exceptions.length >= limits.exceptions) {
    toast(`La limite de ${limits.exceptions} exceptions est atteinte.`);
    return false;
  }
  planning.exceptions.push({
    enabled: true,
    section,
    date: dateIso,
    modeId: silent ? "normal" : modeId,
    silent
  });
  return true;
}

function applyCalendarRange(startIso, endIso) {
  const start = parseIsoDate(startIso);
  const end = parseIsoDate(endIso);
  if (!start || !end) {
    toast("Choisissez une date de début et de fin valides.");
    return;
  }
  const from = start <= end ? start : end;
  const to = start <= end ? end : start;
  const section = Number($("#calendarSection")?.value ?? 255);
  const silent = $("#calendarAction")?.value !== "mode";
  const modeId = $("#calendarModeId")?.value || exceptionModesForSection(section)[0]?.id || "normal";
  if (!silent && !modeId) {
    toast("Aucun mode horaire valide disponible pour cette institution.");
    return;
  }
  let changed = false;
  for (let d = new Date(from); d <= to; d.setDate(d.getDate() + 1)) {
    if (!setCalendarException(formatIsoDate(d), section, silent, modeId, false)) {
      break;
    }
    changed = true;
  }
  if (changed) {
    sortExceptions();
    markUnsaved();
    renderExceptions();
  }
}

function renderExceptions() {
  syncCalendarModeOptions();
  renderExceptionCalendar();
  const container = $("#exceptionList");
  if (!container) return;
  container.innerHTML = planning.exceptions.map((exception, index) => {
    const section = Number(exception.section ?? 255);
    return `<article class="exception-row" data-exception-index="${index}">
      <label class="event-enabled"><input data-exception-field="enabled" type="checkbox" ${exception.enabled ? "checked" : ""}> Actif</label>
      <label>Date<input data-exception-field="date" type="date" value="${escapeHtml(exception.date || "")}" required></label>
      <label>Institution
        <select data-exception-field="section">
          <option value="255" ${section === 255 ? "selected" : ""}>Toute l'école</option>
          ${sectionNames.map((name, value) =>
      `<option value="${value}" ${section === value ? "selected" : ""}>${name}</option>`
    ).join("")}
        </select>
      </label>
      <label class="event-enabled"><input data-exception-field="silent" type="checkbox" ${exception.silent ? "checked" : ""}> Journée silencieuse</label>
      <label class="exception-mode" ${exception.silent ? "hidden" : ""}>Mode horaire
        <select data-exception-field="modeId">
          ${exceptionModeOptions(section, exception.modeId)}
        </select>
      </label>
      <button class="remove" data-action="remove-exception" type="button">Supprimer</button>
    </article>`;
  }).join("") || `<p class="empty-state">Aucune exception configurée.</p>`;
}

function makeModeId(section, name) {
  const base = name.normalize("NFD").replace(/[\u0300-\u036f]/g, "")
    .toLowerCase().replace(/[^a-z0-9]+/g, "-").replace(/^-|-$/g, "")
    .slice(0, 19) || "mode";
  let candidate = base;
  let suffix = 2;
  while (scheduleData.scheduleModes.some((mode) =>
    mode.section === section && mode.id === candidate)) {
    const ending = `-${suffix++}`;
    candidate = `${base.slice(0, 19 - ending.length)}${ending}`;
  }
  return candidate;
}

function addMode(section) {
  if (scheduleData.scheduleModes.length >= limits.modes) {
    toast(`La limite de ${limits.modes} modes est atteinte.`);
    return;
  }
  const name = "Nouveau mode";
  const mode = { section, id: makeModeId(section, name), name };
  scheduleData.scheduleModes.push(mode);
  editingModeId[section] = mode.id;
  markUnsaved();
  renderModesEditor();
}

function duplicateMode(section) {
  const source = currentEditingMode(section);
  if (!source) return;
  if (scheduleData.scheduleModes.length >= limits.modes) {
    toast(`La limite de ${limits.modes} modes est atteinte.`);
    return;
  }
  const name = `${source.name} copie`.slice(0, limits.labelCharacters);
  const copy = { section, id: makeModeId(section, name), name };
  const sourceEvents = planning.events.filter((event) =>
    Number(event.section) === section && event.modeId === source.id);
  if (planning.events.length + sourceEvents.length > limits.events) {
    toast(`La limite de ${limits.events} sonneries serait dépassée.`);
    return;
  }
  scheduleData.scheduleModes.push(copy);
  sourceEvents.forEach((event) => planning.events.push({ ...event, modeId: copy.id }));
  editingModeId[section] = copy.id;
  markUnsaved();
  renderModesEditor();
  toast("Mode dupliqué. Enregistrez pour conserver les changements.");
}

function deleteMode(section) {
  const mode = currentEditingMode(section);
  if (!mode) return;
  if (modesForSection(section).length <= 1) {
    toast("Chaque institution doit conserver au moins un mode.");
    return;
  }
  const usedByEvent = planning.events.some((event) =>
    Number(event.section) === section && event.modeId === mode.id);
  const assignedToDay = scheduleData.dayModes.some((item) =>
    item.section === section && item.modeId === mode.id);
  const selectedAsActive = activeModes.some((item, index) =>
    index === section && item.mode === "custom" && item.modeId === mode.id);
  const usedByException = planning.exceptions.some((exception) =>
    exception.enabled && !exception.silent &&
    (Number(exception.section) === section || Number(exception.section) === 255) &&
    exception.modeId === mode.id);
  if (usedByEvent || assignedToDay || selectedAsActive || usedByException) {
    toast("Ce mode est encore utilisé. Réaffectez ses sonneries, ses jours, exceptions et son mode actif avant suppression.");
    return;
  }
  if (!window.confirm(`Supprimer le mode « ${mode.name} » de ${sectionNames[section]} ?`)) {
    return;
  }
  scheduleData.scheduleModes = scheduleData.scheduleModes.filter((item) => item !== mode);
  editingModeId[section] = modesForSection(section)[0]?.id || "";
  markUnsaved();
  renderModesEditor();
}

function addEvent(section) {
  const mode = currentEditingMode(section);
  if (!mode) return;
  if (planning.events.length >= limits.events) {
    toast(`La limite de ${limits.events} sonneries est atteinte.`);
    return;
  }
  planning.events.push({
    enabled: true, section, days: 127, time: "08:00", label: "",
    modeId: mode.id, pattern: 1
  });
  markUnsaved();
  renderModesEditor();
}

function selectedModeSections() {
  const scope = Number($("#modeScope").value);
  if (scope === 0) {
    return [...document.querySelectorAll(".mode-section-choice:checked")]
      .map((input) => Number(input.value));
  }
  return sectionNames.map((_, index) => index)
    .filter((index) => (scope & (1 << index)) !== 0);
}

function updateModeChoices() {
  const isMultiple = Number($("#modeScope").value) === 0;
  $("#modeSectionChoices").hidden = !isMultiple;
  const sections = selectedModeSections();
  const fields = $("#customModeSelectors");
  fields.replaceChildren();
  for (const section of sections) {
    const label = document.createElement("label");
    label.textContent = sectionNames[section];
    const select = document.createElement("select");
    select.dataset.modeSection = String(section);
    const modes = modesForSection(section);
    modes.forEach((mode) => {
      const option = document.createElement("option");
      option.value = mode.id;
      option.textContent = mode.name;
      select.append(option);
    });
    const current = activeModes[section];
    const preferred = selectedModeBySection[section] ||
      (current?.mode === "custom" ? current.modeId : "");
    if (modes.some((mode) => mode.id === preferred)) select.value = preferred;
    if (modes.length === 0) {
      const option = document.createElement("option");
      option.textContent = "Aucun mode configuré";
      option.value = "";
      select.append(option);
      select.disabled = true;
    }
    label.append(select);
    fields.append(label);
  }
  $("#customModeField").hidden = $("#modeValue").value !== "custom";
}

async function loadPlanning() {
  const [schedule, modes, active] = await Promise.all([
    api("/api/planning"),
    api("/api/modes-horaires"),
    api("/api/mode")
  ]);
  planning = schedule;
  scheduleData = modes;
  activeModes = active.modes || [];
  hasUnsavedChanges = false;
  renderModesEditor();
  updateModeChoices();
}

async function saveSchedule(path, successMessage) {
  for (const mode of scheduleData.scheduleModes) {
    const name = mode.name.trim();
    if (!name || Array.from(name).length > limits.labelCharacters ||
      !mode.id || mode.id.length > limits.modeIdCharacters) {
      toast(`Chaque mode doit avoir un nom valide de 1 à ${limits.labelCharacters} caractères.`);
      return;
    }
  }
  for (const event of planning.events) {
    if (!/^([01]\d|2[0-3]):[0-5]\d$/.test(event.time)) {
      toast("Vérifiez l’heure de chaque sonnerie.");
      return;
    }
    if (Array.from((event.label || "").trim()).length > limits.labelCharacters) {
      toast(`Un nom de sonnerie dépasse ${limits.labelCharacters} caractères.`);
      return;
    }
  }
  for (const exception of planning.exceptions) {
    if (!/^\d{4}-\d{2}-\d{2}$/.test(exception.date || "")) {
      toast("Vérifiez la date de chaque exception.");
      return;
    }
    const dateParts = exception.date.split("-").map(Number);
    const parsedDate = new Date(Date.UTC(dateParts[0], dateParts[1] - 1, dateParts[2]));
    if (parsedDate.getUTCFullYear() !== dateParts[0] ||
      parsedDate.getUTCMonth() !== dateParts[1] - 1 ||
      parsedDate.getUTCDate() !== dateParts[2]) {
      toast("Une exception contient une date invalide.");
      return;
    }
    if (exception.enabled && !exception.silent) {
      const validMode = exceptionModesForSection(Number(exception.section))
        .some((mode) => mode.id === exception.modeId);
      if (!validMode) {
        toast("Choisissez un mode horaire valide pour chaque institution ciblée par l’exception.");
        return;
      }
    }
  }
  const payload = {
    ...planning,
    events: planning.events.map((event) => ({
      ...event,
      label: (event.label || "").trim() || `Sonnerie ${event.time}`
    })),
    scheduleModes: scheduleData.scheduleModes.map((mode) => ({
      ...mode,
      name: mode.name.trim()
    })),
    dayModes: scheduleData.dayModes
  };
  const serialized = JSON.stringify(payload);
  if (new TextEncoder().encode(serialized).length >= limits.planningBytes) {
    toast(`Le planning dépasse la limite de ${Math.floor(limits.planningBytes / 1024)} Ko.`);
    return;
  }
  try {
    await api(path, {
      method: "POST",
      body: serialized
    });
    await loadPlanning();
    toast(successMessage);
  } catch (error) {
    toast(error.message);
  }
}

async function enterApplication() {
  setAuthenticated(true);
  try {
    await loadPlanning();
    await loadStatus();
  } catch (error) {
    toast(error.message);
  }
}

async function checkAuthentication() {
  if (token) {
    try {
      await api("/api/auth/session");
      await enterApplication();
      return;
    } catch {
      token = "";
      sessionStorage.removeItem("authToken");
    }
  }
  try {
    const state = await api("/api/auth/state");
    showLogin(state.forcedChange
      ? "Première connexion : entrez le mot de passe provisoire admin, puis choisissez-en un nouveau."
      : "Connectez-vous pour gérer les modes horaires et les sonneries.");
  } catch (error) {
    showLogin(`Impossible de vérifier l'accès : ${error.message}`);
  }
}

function modeLabelForSection(mode, section) {
  const custom = scheduleData.scheduleModes.find((item) =>
    item.section === section && item.id === mode.modeId);
  if (mode.mode === "custom") return custom?.name || "Mode horaire";
  if (mode.mode === "normal") {
    return mode.modeId ? `Auto · ${custom?.name || "planning du jour"}` : "Journée silencieuse";
  }
  if (mode.mode === "silence") return "Silence";
  if (mode.mode === "manuel") return "Manuel";
  return "Mode inconnu";
}

function renderActiveModes() {
  $("#modeActiveGrid").innerHTML = activeModes.map((mode, section) => {
    const expiry = Number(mode.expiresAt) > 0
      ? `<small>Jusqu’au ${escapeHtml(formatRtcLocalEpoch(mode.expiresAt))}</small>`
      : "";
    return `<div class="active-mode-card"><span>${sectionNames[section]}</span><strong>${escapeHtml(modeLabelForSection(mode, section))}</strong>${expiry}</div>`;
  }).join("");
}

async function loadStatus() {
  const [data, active] = await Promise.all([
    api("/api/etat"),
    api("/api/mode")
  ]);
  if (isRecord(data.limits)) {
    limits = { ...limits, ...data.limits };
    applyClientLimits();
  }
  activeModes = active.modes || [];
  if ($("#modes").classList.contains("active")) {
    activeModes.forEach((mode, section) => {
      if (mode.mode === "custom" && modesForSection(section).some((item) =>
        item.id === mode.modeId)) {
        selectedModeBySection[section] = mode.modeId;
      }
    });
    updateModeChoices();
  }
  renderActiveModes();
  $("#rtcStatus").textContent = data.rtc ? "RTC connecté" : "RTC absent";
  $("#rtcBatteryWarning").hidden = !data.rtcLowBattery;
  $("#stateGrid").innerHTML = `
    <div><dt>Adresse IP</dt><dd>${escapeHtml(data.ip)}</dd></div>
    <div><dt>Connexion réseau</dt><dd>${data.apMode ? "Point d’accès" : data.connected ? "Connecté" : "Déconnecté"}</dd></div>
    <div><dt>RTC</dt><dd>${data.rtc ? "Disponible" : "Absent"}</dd></div>
    ${activeModes.map((current, index) => {
    const expiry = Number(current.expiresAt) > 0
      ? `<small>Jusqu’au ${escapeHtml(formatRtcLocalEpoch(current.expiresAt))}</small>`
      : "";
    return `<div><dt>${sectionNames[index]}</dt><dd>${escapeHtml(modeLabelForSection(current, index))}${expiry}</dd></div>`;
  }).join("")}
    ${data.nextBell?.available
      ? `<div class="next-bell"><dt>Prochaine sonnerie</dt><dd>${escapeHtml(data.nextBell.label)} · ${escapeHtml(sectionNames[Number(data.nextBell.section)] || "Institution")}<small>${escapeHtml(formatRtcLocalDateTime(data.nextBell.localDateTime))}</small></dd></div>`
      : `<div class="next-bell"><dt>Prochaine sonnerie</dt><dd>${data.rtc ? "Aucune prévue" : "RTC indisponible"}</dd></div>`}`;
  await loadRtc();
}

function stopStatusRefresh() {
  if (statusRefreshTimer) clearInterval(statusRefreshTimer);
  statusRefreshTimer = 0;
}

function refreshStatusSafely() {
  if (statusRefreshBusy) return;
  statusRefreshBusy = true;
  loadStatus()
    .then(() => { lastStatusError = ""; })
    .catch((error) => {
      if (lastStatusError !== error.message) {
        toast(`État non actualisé : ${error.message}`);
      }
      lastStatusError = error.message;
    })
    .finally(() => { statusRefreshBusy = false; });
}

function startStatusRefresh() {
  stopStatusRefresh();
  refreshStatusSafely();
  statusRefreshTimer = setInterval(refreshStatusSafely, 15000);
}

async function loadNetworkSettings() {
  const config = await api("/api/network/config");
  $("#wifiSsid").value = config.ssid || "";
  $("#wifiPassword").value = "";
  $("#wifiStatus").textContent = config.apMode
    ? "Le point d’accès de secours est actif."
    : config.connected ? "Connecté au réseau Wi-Fi."
      : "Wi-Fi non connecté.";
}

async function loadBellSettings() {
  const response = await api("/api/parametres/sonneries");
  const form = $("#bellTimingForm");
  for (const input of form.querySelectorAll("[data-bell-timing]")) {
    const key = input.dataset.bellTiming;
    if (key === "stopRelaySection") {
      input.value = String(response.timings?.[key] ?? 255);
      continue;
    }
    const milliseconds = Number(response.timings?.[key]);
    const minimum = Number(response.limits?.[`${key}Min`]);
    const maximum = Number(response.limits?.[`${key}Max`]);
    if (![milliseconds, minimum, maximum].every(Number.isFinite)) {
      throw new Error("Réglages de sonnerie reçus dans un format invalide.");
    }
    input.value = (milliseconds / 1000).toFixed(2);
    input.min = (minimum / 1000).toString();
    input.max = (maximum / 1000).toString();
  }
  const toggleMask = Number(response.timings?.toggleRelayMask || 0);
  for (const input of document.querySelectorAll(".toggle-relay-choice")) {
    input.checked = (toggleMask & (1 << Number(input.value))) !== 0;
  }
  $("#bellTimingStatus").textContent =
    "Réglages conservés sur l’appareil; ils s’appliqueront à la prochaine sonnerie.";
  $("#bellTimingError").textContent = "";
}

async function loadRtc() {
  const rtc = await api("/api/rtc");
  $("#rtcError").textContent = "";
  if (!rtc.available) {
    $("#rtcDateTime").textContent = "RTC indisponible";
    $("#rtcDifference").textContent = "";
    $("#rtcLastSet").textContent = "Vérifiez le module DS3231 et son câblage.";
    return;
  }
  $("#rtcDateTime").textContent = `Heure RTC : ${rtc.localDateTime.replace("T", " ")}`;
  const browserLocalEpoch = Math.floor(Date.now() / 1000) -
    new Date().getTimezoneOffset() * 60;
  const difference = Math.round(rtc.rtcEpoch - browserLocalEpoch);
  const direction = difference > 0 ? "avance" : difference < 0 ? "retarde" : "est à l’heure";
  const magnitude = Math.abs(difference);
  const amount = magnitude >= 3600
    ? `${Math.floor(magnitude / 3600)} h ${Math.floor((magnitude % 3600) / 60)} min`
    : magnitude >= 60
      ? `${Math.floor(magnitude / 60)} min ${magnitude % 60} s`
      : `${magnitude} s`;
  $("#rtcDifference").textContent =
    `Écart navigateur : le RTC ${direction}${magnitude ? ` de ${amount}` : ""}.`;
  const sources = {
    "web-synchronisation": "synchronisation navigateur",
    "web-manuel": "réglage manuel"
  };
  $("#rtcLastSet").textContent = rtc.hasLastSet
    ? `Dernier réglage (${sources[rtc.lastSetSource] || rtc.lastSetSource}) : ${rtc.lastSetLocalDateTime.replace("T", " ")}`
    : "Aucun réglage RTC effectué depuis le démarrage.";
}

function renderJournal() {
  const filter = $("#journalFilter").value.trim().toLocaleLowerCase("fr");
  const filtered = journalEntries.filter((entry) =>
    entry.toLocaleLowerCase("fr").includes(filter));
  $("#journalEntries").innerHTML = filtered.map((entry) =>
    `<div>${escapeHtml(entry)}</div>`).join("") ||
    `<p class="empty-state">${filter ? "Aucune entrée ne correspond à ce filtre." : "Le journal est vide."}</p>`;
}

async function loadJournal() {
  const data = await api("/api/journal");
  journalEntries = data.entries || [];
  renderJournal();
}

function downloadTextFile(filename, contents, type) {
  const url = URL.createObjectURL(new Blob([contents], { type }));
  const link = document.createElement("a");
  link.href = url;
  link.download = filename;
  link.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}

function journalColumns(entry) {
  const parts = entry.split("|");
  return [parts.shift() || "", parts.shift() || "", parts.join("|")];
}

function csvCell(value) {
  return `"${String(value).replace(/"/g, '""')}"`;
}

document.querySelectorAll(".tab").forEach((tab) => tab.addEventListener("click", () => {
  stopStatusRefresh();
  document.querySelectorAll(".tab, .view").forEach((element) => element.classList.remove("active"));
  tab.classList.add("active");
  document.getElementById(tab.dataset.view).classList.add("active");
  if (tab.dataset.view === "etat") startStatusRefresh();
  if (tab.dataset.view === "modes") refreshStatusSafely();
  if (tab.dataset.view === "journal") loadJournal().catch((error) => toast(error.message));
  if (tab.dataset.view === "settings") {
    loadNetworkSettings().catch((error) => toast(error.message));
    loadBellSettings().catch((error) => {
      $("#bellTimingStatus").textContent = "Impossible de charger les durées.";
      $("#bellTimingError").textContent = error.message;
    });
  }
  if (tab.dataset.view === "scheduleModes") renderModesEditor();
}));

$("#scheduleModeGroups").addEventListener("input", (event) => {
  if (event.target.dataset.action === "rename-mode") {
    const section = Number(event.target.dataset.section);
    const mode = scheduleData.scheduleModes.find((item) =>
      item.section === section && item.id === event.target.dataset.modeId);
    if (mode) {
      mode.name = event.target.value;
      markUnsaved();
    }
    return;
  }
  if (!event.target.dataset.field) return;
  markUnsaved();
});

$("#scheduleModeGroups").addEventListener("change", (event) => {
  const action = event.target.dataset.action;
  const section = Number(event.target.dataset.section);
  if (action === "select-mode") {
    editingModeId[section] = event.target.value;
    renderModesEditor();
    return;
  }
  if (action === "assign-day") {
    const weekday = Number(event.target.dataset.weekday);
    const assignment = scheduleData.dayModes.find((item) =>
      item.section === section && item.weekday === weekday);
    if (assignment) assignment.modeId = event.target.value;
    else scheduleData.dayModes.push({
      section, weekday, modeId: event.target.value
    });
    markUnsaved();
    return;
  }
  const row = event.target.closest("[data-event-index]");
  if (!row) return;
  const bell = planning.events[Number(row.dataset.eventIndex)];
  const field = event.target.dataset.field;
  if (field === "enabled") bell.enabled = event.target.checked;
  else if (field === "time") bell.time = event.target.value;
  else if (field === "label") bell.label = event.target.value;
  else if (field === "pattern") bell.pattern = Number(event.target.value);
  else if (field === "modeId") {
    bell.modeId = event.target.value;
    renderModesEditor();
  }
  else if (field === "day") {
    const day = Number(event.target.value);
    bell.days = event.target.checked
      ? Number(bell.days || 0) | (1 << day)
      : Number(bell.days || 0) & ~(1 << day);
  }
  markUnsaved();
});

$("#exceptionList").addEventListener("change", (event) => {
  const row = event.target.closest("[data-exception-index]");
  if (!row) return;
  const exception = planning.exceptions[Number(row.dataset.exceptionIndex)];
  const field = event.target.dataset.exceptionField;
  if (field === "enabled") exception.enabled = event.target.checked;
  else if (field === "date") exception.date = event.target.value;
  else if (field === "section") {
    exception.section = Number(event.target.value);
    exception.modeId = exceptionModesForSection(exception.section)[0]?.id || "";
    renderExceptions();
  } else if (field === "silent") {
    exception.silent = event.target.checked;
    renderExceptions();
  } else if (field === "modeId") exception.modeId = event.target.value;
  markUnsaved();
});

$("#scheduleModeGroups").addEventListener("click", (event) => {
  const button = event.target.closest("[data-action]");
  if (!button) return;
  const section = Number(button.dataset.section);
  if (button.dataset.action === "add-mode") addMode(section);
  else if (button.dataset.action === "duplicate-mode") duplicateMode(section);
  else if (button.dataset.action === "delete-mode") deleteMode(section);
  else if (button.dataset.action === "add-event") addEvent(section);
  else if (button.dataset.action === "remove-event") {
    const row = button.closest("[data-event-index]");
    planning.events.splice(Number(row.dataset.eventIndex), 1);
    markUnsaved();
    renderModesEditor();
  }
});

$("#addException").addEventListener("click", () => {
  if (planning.exceptions.length >= limits.exceptions) {
    toast(`La limite de ${limits.exceptions} exceptions est atteinte.`);
    return;
  }
  const date = formatIsoDate(new Date());
  planning.exceptions.push({
    enabled: true, section: 255, date, modeId: "normal", silent: true
  });
  sortExceptions();
  markUnsaved();
  renderExceptions();
});

$("#calendarPrevMonth").addEventListener("click", () => {
  calendarCursor = new Date(calendarCursor.getFullYear(), calendarCursor.getMonth() - 1, 1);
  renderExceptionCalendar();
});

$("#calendarNextMonth").addEventListener("click", () => {
  calendarCursor = new Date(calendarCursor.getFullYear(), calendarCursor.getMonth() + 1, 1);
  renderExceptionCalendar();
});

$("#calendarToday").addEventListener("click", () => {
  const now = new Date();
  calendarCursor = new Date(now.getFullYear(), now.getMonth(), 1);
  renderExceptionCalendar();
});

$("#calendarSection").addEventListener("change", () => {
  syncCalendarModeOptions();
  renderExceptionCalendar();
});

$("#calendarAction").addEventListener("change", () => {
  syncCalendarModeOptions();
});

$("#exceptionCalendarGrid").addEventListener("click", (event) => {
  const button = event.target.closest("[data-calendar-date]");
  if (!button) return;
  const dateIso = button.dataset.calendarDate;
  if (event.shiftKey && calendarLastClickedDate) {
    applyCalendarRange(calendarLastClickedDate, dateIso);
    calendarLastClickedDate = dateIso;
    return;
  }
  const section = Number($("#calendarSection")?.value ?? 255);
  const silent = $("#calendarAction")?.value !== "mode";
  const modeId = $("#calendarModeId")?.value || exceptionModesForSection(section)[0]?.id || "normal";
  if (!silent && !modeId) {
    toast("Aucun mode horaire valide disponible pour cette institution.");
    return;
  }
  if (setCalendarException(dateIso, section, silent, modeId, true)) {
    calendarLastClickedDate = dateIso;
    sortExceptions();
    markUnsaved();
    renderExceptions();
  }
});

$("#calendarApplyRange").addEventListener("click", () => {
  applyCalendarRange($("#calendarRangeStart").value, $("#calendarRangeEnd").value);
});

$("#exceptionList").addEventListener("click", (event) => {
  const button = event.target.closest('[data-action="remove-exception"]');
  if (!button) return;
  const row = button.closest("[data-exception-index]");
  planning.exceptions.splice(Number(row.dataset.exceptionIndex), 1);
  markUnsaved();
  renderExceptions();
});

$("#saveScheduleModes").addEventListener("click", () =>
  saveSchedule("/api/modes-horaires", "Modes horaires enregistrés."));

$("#exportPlanning").addEventListener("click", () => {
  const planningExport = {
    events: planning.events,
    exceptions: planning.exceptions,
    scheduleModes: scheduleData.scheduleModes,
    dayModes: scheduleData.dayModes
  };
  const serialized = JSON.stringify(planningExport);
  if (new TextEncoder().encode(serialized).length >= limits.planningBytes) {
    toast(`Le planning dépasse la limite de ${Math.floor(limits.planningBytes / 1024)} Ko et ne peut pas être exporté.`);
    return;
  }
  downloadTextFile("planning-sonneries.json", serialized, "application/json");
});

$("#importPlanning").addEventListener("change", async (event) => {
  const file = event.target.files[0];
  event.target.value = "";
  if (!file) return;
  try {
    const text = await file.text();
    if (new TextEncoder().encode(text).length >= limits.planningBytes) {
      throw new Error(`Le fichier dépasse la limite de ${Math.floor(limits.planningBytes / 1024)} Ko.`);
    }
    const imported = JSON.parse(text);
    if (!validateImportedPlanning(imported)) {
      throw new Error("Le JSON ne correspond pas au format du planning ou dépasse les quotas.");
    }
    if (!window.confirm("L’import remplacera le planning actuellement affiché. Continuer ?")) {
      return;
    }
    planning = {
      events: imported.events,
      exceptions: imported.exceptions
    };
    scheduleData = {
      scheduleModes: imported.scheduleModes,
      dayModes: imported.dayModes
    };
    hasUnsavedChanges = true;
    renderModesEditor();
    updateModeChoices();
    toast("Planning importé. Vérifiez-le puis enregistrez pour l’appliquer.");
  } catch (error) {
    toast(`Import impossible : ${error.message}`);
  }
});

$("#importPlanningButton").addEventListener("click", () =>
  $("#importPlanning").click());

$("#modeForm").addEventListener("submit", async (event) => {
  event.preventDefault();
  const sections = selectedModeSections();
  if (sections.length === 0) {
    toast("Sélectionnez au moins une institution.");
    return;
  }
  const scope = sections.reduce((mask, section) => mask | (1 << section), 0);
  const modeIds = [];
  if ($("#modeValue").value === "custom") {
    for (const select of $("#customModeSelectors").querySelectorAll("select")) {
      const section = Number(select.dataset.modeSection);
      if (!select.value) {
        toast(`Aucun mode horaire n'est configuré pour ${sectionNames[section]}.`);
        return;
      }
      selectedModeBySection[section] = select.value;
      modeIds.push({ section, modeId: select.value });
    }
  }
  try {
    await api("/api/mode", {
      method: "POST",
      body: JSON.stringify({
        scope,
        mode: $("#modeValue").value,
        modeId: modeIds[0]?.modeId || "normal",
        modeIds,
        duration: $("#modeDuration").value
      })
    });
    await loadStatus();
    toast("Mode appliqué.");
  } catch (error) {
    toast(error.message);
  }
});
$("#modeScope").addEventListener("change", updateModeChoices);
document.querySelectorAll(".mode-section-choice").forEach((input) =>
  input.addEventListener("change", updateModeChoices));
$("#modeValue").addEventListener("change", () => {
  updateModeChoices();
});
$("#customModeSelectors").addEventListener("change", (event) => {
  const select = event.target.closest("[data-mode-section]");
  if (select) selectedModeBySection[Number(select.dataset.modeSection)] = select.value;
});
$("#testBell").addEventListener("click", async () => {
  try {
    const result = await api("/api/test", { method: "POST", body: "{}" });
    toast(result.started ? "Test lancé en simulation, sans relais."
      : "Test non lancé : vérifiez le mode Silence ou une sonnerie en cours.");
  } catch (error) {
    toast(error.message);
  }
});

$("#manualBellScope").addEventListener("change", () => {
  $("#manualBellSectionChoices").hidden =
    Number($("#manualBellScope").value) !== 0;
});

$("#manualBellForm").addEventListener("submit", async (event) => {
  event.preventDefault();
  const selectedScope = Number($("#manualBellScope").value);
  const scope = selectedScope === 0
    ? [...document.querySelectorAll(".manual-bell-section-choice:checked")]
      .reduce((mask, input) => mask | (1 << Number(input.value)), 0)
    : selectedScope;
  if (scope < 1 || scope > 7) {
    toast("Sélectionnez au moins une institution.");
    return;
  }
  try {
    await api("/api/sonnerie-manuelle", {
      method: "POST",
      body: JSON.stringify({
        scope,
        pattern: $("#manualBellPattern").value
      })
    });
    toast("Sonnerie manuelle déclenchée.");
  } catch (error) {
    toast(error.message);
  }
});

$("#stopBells").addEventListener("click", async (event) => {
  const button = event.currentTarget;
  button.disabled = true;
  $("#stopBellsStatus").textContent = "Arrêt en cours…";
  try {
    const result = await api("/api/arret", {
      method: "POST",
      body: "{}"
    });
    const message = result.stopped
      ? "Arrêt envoyé aux sorties actives et aux relais configurés."
      : "Sorties mises au repos; aucune sonnerie suivie et aucun relais Arrêt dédié.";
    $("#stopBellsStatus").textContent = message;
    toast(message);
  } catch (error) {
    $("#stopBellsStatus").textContent = error.message;
  } finally {
    button.disabled = false;
  }
});

$("#journalFilter").addEventListener("input", renderJournal);

$("#syncRtc").addEventListener("click", async () => {
  $("#rtcError").textContent = "";
  const browserNow = new Date();
  try {
    await api("/api/rtc/synchroniser", {
      method: "POST",
      body: JSON.stringify({
        utcEpoch: Math.floor(browserNow.getTime() / 1000),
        timezoneOffsetMinutes: -browserNow.getTimezoneOffset()
      })
    });
    await loadRtc();
    toast("Horloge RTC synchronisée avec le navigateur.");
  } catch (error) {
    $("#rtcError").textContent = error.message;
  }
});

$("#manualRtcForm").addEventListener("submit", async (event) => {
  event.preventDefault();
  $("#rtcError").textContent = "";
  const date = $("#rtcDate").value;
  const rawTime = $("#rtcTime").value;
  const time = rawTime.length === 5 ? `${rawTime}:00` : rawTime;
  if (!/^\d{4}-\d{2}-\d{2}$/.test(date) ||
    !/^(?:[01]\d|2[0-3]):[0-5]\d:[0-5]\d$/.test(time)) {
    $("#rtcError").textContent = "Saisissez une date et une heure valides.";
    return;
  }
  try {
    await api("/api/rtc/regler", {
      method: "POST",
      body: JSON.stringify({ date, time })
    });
    await loadRtc();
    toast("Heure RTC réglée.");
  } catch (error) {
    $("#rtcError").textContent = error.message;
  }
});
$("#refreshJournal").addEventListener("click", () =>
  loadJournal().catch((error) => toast(error.message)));

$("#exportJournalTxt").addEventListener("click", () => {
  downloadTextFile("journal-sonneries.txt", journalEntries.join("\r\n"),
    "text/plain;charset=utf-8");
});

$("#exportJournalCsv").addEventListener("click", () => {
  const rows = [["Horodatage", "Catégorie", "Détail"],
  ...journalEntries.map(journalColumns)];
  const csv = `\uFEFF${rows.map((row) => row.map(csvCell).join(";")).join("\r\n")}`;
  downloadTextFile("journal-sonneries.csv", csv, "text/csv;charset=utf-8");
});

$("#clearJournal").addEventListener("click", async () => {
  if (!window.confirm("Effacer toutes les entrées du journal en mémoire ? Cette action est irréversible.")) {
    return;
  }
  try {
    await api("/api/journal/effacer", {
      method: "POST",
      body: "{}"
    });
    journalEntries = [];
    renderJournal();
    toast("Journal effacé.");
  } catch (error) {
    toast(error.message);
  }
});

$("#wifiForm").addEventListener("submit", async (event) => {
  event.preventDefault();
  $("#wifiSettingsError").textContent = "";
  const button = event.currentTarget.querySelector('button[type="submit"]');
  button.disabled = true;
  try {
    await api("/api/network/config", {
      method: "POST",
      body: JSON.stringify({
        ssid: $("#wifiSsid").value,
        password: $("#wifiPassword").value
      })
    });
    $("#wifiPassword").value = "";
    $("#wifiStatus").textContent = "Identifiants enregistrés. Redémarrage de l’ESP32 en cours.";
    toast("Wi-Fi enregistré. L’appareil redémarre.");
  } catch (error) {
    $("#wifiSettingsError").textContent = error.message;
  } finally {
    button.disabled = false;
  }
});

$("#bellTimingForm").addEventListener("submit", async (event) => {
  event.preventDefault();
  const form = event.currentTarget;
  const button = form.querySelector('button[type="submit"]');
  const timings = {};
  for (const input of form.querySelectorAll("[data-bell-timing]")) {
    const key = input.dataset.bellTiming;
    if (key === "stopRelaySection") {
      const section = Number(input.value);
      if (![0, 1, 2, 255].includes(section)) {
        $("#bellTimingError").textContent =
          "Sélectionnez un relais valide pour l’arrêt général.";
        input.focus();
        return;
      }
      timings.stopRelaySection = section;
      continue;
    }
    const seconds = Number(input.value);
    const minimum = Number(input.min);
    const maximum = Number(input.max);
    if (!Number.isFinite(seconds) || seconds < minimum || seconds > maximum) {
      $("#bellTimingError").textContent =
        "Vérifiez chaque durée; les limites sont indiquées sous les champs.";
      input.focus();
      return;
    }
    timings[key] = Math.round(seconds * 1000);
  }
  timings.toggleRelayMask = [...document.querySelectorAll(".toggle-relay-choice:checked")]
    .reduce((mask, input) => mask | (1 << Number(input.value)), 0);
  if (timings.stopRelaySection !== 255 &&
      (timings.toggleRelayMask & (1 << timings.stopRelaySection)) !== 0) {
    $("#bellTimingError").textContent =
      "Le relais dédié à l’arrêt doit rester en mode commande maintenue.";
    $("#stopRelaySection").focus();
    return;
  }

  $("#bellTimingError").textContent = "";
  $("#bellTimingStatus").textContent = "Enregistrement des réglages…";
  button.disabled = true;
  try {
    await api("/api/parametres/sonneries", {
      method: "POST",
      body: JSON.stringify(timings)
    });
    await loadBellSettings();
    toast("Réglages de sonnerie enregistrés.");
  } catch (error) {
    $("#bellTimingStatus").textContent = "Les réglages n’ont pas été modifiés.";
    $("#bellTimingError").textContent = error.message;
  } finally {
    button.disabled = false;
  }
});

$("#settingsPasswordForm").addEventListener("submit", async (event) => {
  event.preventDefault();
  const form = event.currentTarget;
  $("#settingsPasswordError").textContent = "";
  if ($("#settingsNewPassword").value !== $("#settingsConfirmPassword").value) {
    $("#settingsPasswordError").textContent = "Les deux nouveaux mots de passe ne correspondent pas.";
    return;
  }
  const button = form.querySelector('button[type="submit"]');
  button.disabled = true;
  try {
    const result = await api("/api/auth/change-password", {
      method: "POST",
      body: JSON.stringify({
        currentPassword: $("#settingsCurrentPassword").value,
        newPassword: $("#settingsNewPassword").value
      })
    });
    token = result.token;
    sessionStorage.setItem("authToken", token);
    form.reset();
    toast("Mot de passe Web modifié.");
  } catch (error) {
    $("#settingsPasswordError").textContent = error.message;
  } finally {
    button.disabled = false;
  }
});

$("#menuPinForm").addEventListener("submit", async (event) => {
  event.preventDefault();
  const form = event.currentTarget;
  $("#menuPinError").textContent = "";
  const button = form.querySelector('button[type="submit"]');
  button.disabled = true;
  try {
    await api("/api/menu/pin", {
      method: "POST",
      body: JSON.stringify({ pin: $("#menuPin").value })
    });
    form.reset();
    toast("Code PIN du boîtier modifié.");
  } catch (error) {
    $("#menuPinError").textContent = error.message;
  } finally {
    button.disabled = false;
  }
});

$("#emergencyForm").addEventListener("submit", async (event) => {
  event.preventDefault();
  const form = event.currentTarget;
  $("#emergencyError").textContent = "";
  if ($("#emergencyPhrase").value !== "URGENCE") {
    $("#emergencyError").textContent = "Saisissez exactement URGENCE pour continuer.";
    return;
  }
  if (!window.confirm("Confirmez une dernière fois l’activation immédiate des trois relais ?")) {
    return;
  }
  const button = form.querySelector('button[type="submit"]');
  button.disabled = true;
  try {
    await api("/api/urgence", {
      method: "POST",
      body: JSON.stringify({
        confirmation: "URGENCE",
        secondConfirmation: true
      })
    });
    form.reset();
    toast("Alerte d’urgence déclenchée et inscrite au journal.");
  } catch (error) {
    $("#emergencyError").textContent = error.message;
  } finally {
    button.disabled = false;
  }
});

$("#loginForm").addEventListener("submit", async (event) => {
  event.preventDefault();
  $("#loginError").textContent = "";
  try {
    const result = await postJson("/api/auth/login", {
      password: $("#loginPassword").value
    });
    token = result.token;
    sessionStorage.setItem("authToken", token);
    forcedPasswordChange = Boolean(result.forcedChange);
    if (result.forcedChange) {
      $("#currentPassword").value = $("#loginPassword").value;
      showPasswordChange();
      return;
    }
    await enterApplication();
  } catch (error) {
    $("#loginError").textContent = error.message;
  }
});

$("#changePasswordForm").addEventListener("submit", async (event) => {
  event.preventDefault();
  $("#passwordError").textContent = "";
  const newPassword = $("#newPassword").value;
  if (newPassword !== $("#confirmPassword").value) {
    $("#passwordError").textContent = "Les deux nouveaux mots de passe ne correspondent pas.";
    return;
  }
  try {
    const result = await postJson("/api/auth/change-password", {
      currentPassword: $("#currentPassword").value,
      newPassword
    });
    token = result.token;
    sessionStorage.setItem("authToken", token);
    forcedPasswordChange = false;
    toast("Mot de passe modifié.");
    await enterApplication();
  } catch (error) {
    $("#passwordError").textContent = error.message;
  }
});

$("#logout").addEventListener("click", async () => {
  try {
    await api("/api/auth/logout", { method: "POST", body: "{}" });
  } catch {
    // Le jeton est supprimé localement même si le réseau est indisponible.
  }
  token = "";
  sessionStorage.removeItem("authToken");
  showLogin("Vous êtes déconnecté.");
});

window.addEventListener("beforeunload", (event) => {
  if (!hasUnsavedChanges) return;
  event.preventDefault();
  event.returnValue = "";
});

checkAuthentication();
