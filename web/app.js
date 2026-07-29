const state = {
  endpoint: localStorage.getItem("synthsuit-endpoint") ||
    "http://synthsuit.local",
  connected: false,
  applyingRemoteState: false,
  pollTimer: null,
  saveTimer: null,
  patchInFlight: false,
  pendingPatch: {},
};

function envelopeElements(prefix) {
  return {
    attack: document.querySelector(`#${prefix}-attack`),
    attackOutput: document.querySelector(`#${prefix}-attack-output`),
    decay: document.querySelector(`#${prefix}-decay`),
    decayOutput: document.querySelector(`#${prefix}-decay-output`),
    sustain: document.querySelector(`#${prefix}-sustain`),
    sustainOutput: document.querySelector(`#${prefix}-sustain-output`),
    release: document.querySelector(`#${prefix}-release`),
    releaseOutput: document.querySelector(`#${prefix}-release-output`),
  };
}

const elements = {
  address: document.querySelector("#device-address"),
  connect: document.querySelector("#connect-button"),
  connectionLabel: document.querySelector("#connection-label"),
  deviceIp: document.querySelector("#device-ip"),
  pitch: document.querySelector("#pitch-readout"),
  gate: document.querySelector("#gate-readout"),
  master: document.querySelector("#master-level"),
  masterOutput: document.querySelector("#master-output"),
  amplitudeEnvelope: envelopeElements("amplitude"),
  filterPanel: document.querySelector(".filter-panel"),
  filterEnabled: document.querySelector("#filter-enabled"),
  cutoff: document.querySelector("#filter-cutoff"),
  cutoffOutput: document.querySelector("#cutoff-output"),
  resonance: document.querySelector("#filter-resonance"),
  resonanceOutput: document.querySelector("#resonance-output"),
  filterEnvelopeAmount: document.querySelector("#filter-envelope-amount"),
  filterEnvelopeAmountOutput: document.querySelector(
    "#filter-envelope-amount-output",
  ),
  filterEnvelope: envelopeElements("filter"),
  oscillatorGrid: document.querySelector("#oscillator-grid"),
  oscillatorTemplate: document.querySelector("#oscillator-template"),
  saveState: document.querySelector("#save-state"),
};

const oscillatorElements = [];

function normalizedEndpoint(value) {
  const withProtocol = /^https?:\/\//i.test(value)
    ? value
    : `http://${value}`;
  return withProtocol.replace(/\/+$/, "");
}

function cutoffFromSlider(value) {
  const minimum = 40;
  const maximum = 18000;
  return minimum * Math.pow(maximum / minimum, Number(value) / 1000);
}

function sliderFromCutoff(value) {
  const minimum = 40;
  const maximum = 18000;
  return Math.log(Number(value) / minimum) /
    Math.log(maximum / minimum) * 1000;
}

function frequencyLabel(value) {
  if (value >= 1000) {
    return `${(value / 1000).toFixed(value >= 10000 ? 1 : 2)} kHz`;
  }
  return `${Math.round(value)} Hz`;
}

function durationLabel(value) {
  const milliseconds = Number(value);
  if (milliseconds >= 1000) {
    return `${(milliseconds / 1000).toFixed(2)} s`;
  }
  return `${Math.round(milliseconds)} ms`;
}

function renderEnvelope(controls, envelope) {
  controls.attack.value = envelope.attackMs;
  controls.attackOutput.textContent = durationLabel(envelope.attackMs);
  controls.decay.value = envelope.decayMs;
  controls.decayOutput.textContent = durationLabel(envelope.decayMs);
  controls.sustain.value = envelope.sustainLevel;
  controls.sustainOutput.textContent =
    `${Math.round(Number(envelope.sustainLevel) * 100)}%`;
  controls.release.value = envelope.releaseMs;
  controls.releaseOutput.textContent = durationLabel(envelope.releaseMs);
}

function bindEnvelope(controls, createPatch) {
  const timeControls = [
    [controls.attack, controls.attackOutput, "attackMs"],
    [controls.decay, controls.decayOutput, "decayMs"],
    [controls.release, controls.releaseOutput, "releaseMs"],
  ];

  timeControls.forEach(([input, output, property]) => {
    input.addEventListener("input", () => {
      output.textContent = durationLabel(input.value);
      schedulePatch(createPatch({ [property]: Number(input.value) }));
    });
  });

  controls.sustain.addEventListener("input", () => {
    controls.sustainOutput.textContent =
      `${Math.round(Number(controls.sustain.value) * 100)}%`;
    schedulePatch(createPatch({
      sustainLevel: Number(controls.sustain.value),
    }));
  });
}

function setConnection(connected, message = "") {
  state.connected = connected;
  document.body.classList.toggle("connected", connected);
  elements.connectionLabel.textContent = connected ? "CONNECTED" : "OFFLINE";
  elements.connect.textContent = connected ? "RECONNECT" : "CONNECT";
  if (message) {
    elements.saveState.textContent = message;
  }
}

async function api(path, options = {}) {
  const response = await fetch(`${state.endpoint}${path}`, {
    ...options,
    headers: {
      "Content-Type": "application/json",
      ...(options.headers || {}),
    },
  });

  if (!response.ok) {
    let message = `Device returned ${response.status}`;
    try {
      const error = await response.json();
      message = error.error || message;
    } catch {
      // Preserve the status-based message when the response is not JSON.
    }
    throw new Error(message);
  }

  if (response.status === 204) {
    return null;
  }
  return response.json();
}

function createOscillators() {
  for (let index = 0; index < 4; index += 1) {
    const card = elements.oscillatorTemplate.content
      .firstElementChild.cloneNode(true);
    card.dataset.index = String(index);
    card.querySelector(".osc-number").textContent =
      String(index + 1).padStart(2, "0");

    const controls = {
      card,
      enabled: card.querySelector(".osc-enabled"),
      waveformButtons: [...card.querySelectorAll(".waveform-choices button")],
      octaveButtons: [...card.querySelectorAll(".octave-choices button")],
      level: card.querySelector(".osc-level"),
      levelOutput: card.querySelector(".level-output"),
    };

    controls.enabled.addEventListener("change", () => {
      patchOscillator(index, { enabled: controls.enabled.checked });
    });

    controls.waveformButtons.forEach((button) => {
      button.addEventListener("click", () => {
        selectButton(controls.waveformButtons, button.dataset.value);
        patchOscillator(index, { waveform: button.dataset.value });
      });
    });

    controls.octaveButtons.forEach((button) => {
      button.addEventListener("click", () => {
        selectButton(controls.octaveButtons, button.dataset.value);
        patchOscillator(index, { octave: Number(button.dataset.value) });
      });
    });

    controls.level.addEventListener("input", () => {
      controls.levelOutput.textContent =
        `${Math.round(Number(controls.level.value) * 100)}%`;
      schedulePatch({
        oscillators: [{
          index,
          level: Number(controls.level.value),
        }],
      });
    });

    oscillatorElements.push(controls);
    elements.oscillatorGrid.append(card);
  }
}

function selectButton(buttons, value) {
  buttons.forEach((button) => {
    button.classList.toggle("selected", button.dataset.value === String(value));
  });
}

function renderState(deviceState) {
  state.applyingRemoteState = true;

  elements.deviceIp.textContent =
    deviceState.device?.ip || state.endpoint.replace(/^https?:\/\//, "");
  elements.pitch.textContent =
    `${Number(deviceState.baseFrequencyHz).toFixed(1)} Hz`;
  elements.gate.textContent = deviceState.gate ? "PLAYING" : "RELEASED";
  elements.gate.style.color = deviceState.gate ? "var(--acid)" : "";

  elements.master.value = deviceState.masterLevel;
  elements.masterOutput.textContent =
    `${Math.round(Number(deviceState.masterLevel) * 100)}%`;

  renderEnvelope(elements.amplitudeEnvelope, deviceState.amplitudeEnvelope);

  elements.filterEnabled.checked = deviceState.filter.enabled;
  elements.filterPanel.classList.toggle(
    "filter-disabled",
    !deviceState.filter.enabled,
  );
  elements.cutoff.value = sliderFromCutoff(deviceState.filter.cutoffHz);
  elements.cutoffOutput.textContent =
    frequencyLabel(deviceState.filter.cutoffHz);
  elements.resonance.value = deviceState.filter.resonance;
  elements.resonanceOutput.textContent =
    `${Math.round(Number(deviceState.filter.resonance) * 100)}%`;
  elements.filterEnvelopeAmount.value = deviceState.filter.envelopeAmount;
  elements.filterEnvelopeAmountOutput.textContent =
    `${Math.round(Number(deviceState.filter.envelopeAmount) * 100)}%`;
  renderEnvelope(elements.filterEnvelope, deviceState.filter.envelope);

  deviceState.oscillators.forEach((oscillator) => {
    const controls = oscillatorElements[oscillator.index];
    if (!controls) {
      return;
    }
    controls.enabled.checked = oscillator.enabled;
    selectButton(controls.waveformButtons, oscillator.waveform);
    selectButton(controls.octaveButtons, oscillator.octave);
    controls.level.value = oscillator.level;
    controls.levelOutput.textContent =
      `${Math.round(Number(oscillator.level) * 100)}%`;
  });

  state.applyingRemoteState = false;
}

async function connect() {
  state.endpoint = normalizedEndpoint(elements.address.value.trim());
  elements.address.value = state.endpoint;
  localStorage.setItem("synthsuit-endpoint", state.endpoint);
  elements.saveState.textContent = "CONNECTING…";

  try {
    const deviceState = await api("/api/v1/state");
    renderState(deviceState);
    setConnection(true, "CONTROLS SYNCHRONIZED");
    startPolling();
  } catch (error) {
    setConnection(false, error.message.toUpperCase());
    clearInterval(state.pollTimer);
  }
}

function startPolling() {
  clearInterval(state.pollTimer);
  state.pollTimer = setInterval(async () => {
    if (!state.connected || state.saveTimer || state.patchInFlight) {
      return;
    }
    try {
      renderState(await api("/api/v1/state"));
    } catch (error) {
      setConnection(false, error.message.toUpperCase());
    }
  }, 1000);
}

async function sendPatch(patch) {
  if (!state.connected || state.applyingRemoteState) {
    return;
  }

  elements.saveState.textContent = "SENDING…";
  state.patchInFlight = true;
  try {
    const deviceState = await api("/api/v1/state", {
      method: "PATCH",
      body: JSON.stringify(patch),
    });
    renderState(deviceState);
    elements.saveState.textContent = "APPLIED";
  } catch (error) {
    setConnection(false, error.message.toUpperCase());
  } finally {
    state.patchInFlight = false;
  }
}

function schedulePatch(patch) {
  if (patch.masterLevel !== undefined) {
    state.pendingPatch.masterLevel = patch.masterLevel;
  }
  if (patch.amplitudeEnvelope) {
    state.pendingPatch.amplitudeEnvelope = {
      ...(state.pendingPatch.amplitudeEnvelope || {}),
      ...patch.amplitudeEnvelope,
    };
  }
  if (patch.filter) {
    const pendingFilter = state.pendingPatch.filter || {};
    state.pendingPatch.filter = {
      ...pendingFilter,
      ...patch.filter,
    };
    if (patch.filter.envelope) {
      state.pendingPatch.filter.envelope = {
        ...(pendingFilter.envelope || {}),
        ...patch.filter.envelope,
      };
    }
  }
  if (patch.oscillators) {
    const pendingOscillators = state.pendingPatch.oscillators || [];
    patch.oscillators.forEach((update) => {
      const existing = pendingOscillators.find(
        (oscillator) => oscillator.index === update.index,
      );
      if (existing) {
        Object.assign(existing, update);
      } else {
        pendingOscillators.push({ ...update });
      }
    });
    state.pendingPatch.oscillators = pendingOscillators;
  }

  clearTimeout(state.saveTimer);
  state.saveTimer = setTimeout(async () => {
    state.saveTimer = null;
    const pendingPatch = state.pendingPatch;
    state.pendingPatch = {};
    await sendPatch(pendingPatch);
  }, 80);
}

function patchOscillator(index, patch) {
  sendPatch({
    oscillators: [{ index, ...patch }],
  });
}

elements.connect.addEventListener("click", connect);
elements.address.addEventListener("keydown", (event) => {
  if (event.key === "Enter") {
    connect();
  }
});

elements.master.addEventListener("input", () => {
  elements.masterOutput.textContent =
    `${Math.round(Number(elements.master.value) * 100)}%`;
  schedulePatch({ masterLevel: Number(elements.master.value) });
});

bindEnvelope(
  elements.amplitudeEnvelope,
  (envelope) => ({ amplitudeEnvelope: envelope }),
);

elements.filterEnabled.addEventListener("change", () => {
  const enabled = elements.filterEnabled.checked;
  elements.filterPanel.classList.toggle("filter-disabled", !enabled);
  sendPatch({ filter: { enabled } });
});

elements.cutoff.addEventListener("input", () => {
  const cutoffHz = cutoffFromSlider(elements.cutoff.value);
  elements.cutoffOutput.textContent = frequencyLabel(cutoffHz);
  schedulePatch({ filter: { cutoffHz } });
});

elements.resonance.addEventListener("input", () => {
  elements.resonanceOutput.textContent =
    `${Math.round(Number(elements.resonance.value) * 100)}%`;
  schedulePatch({
    filter: { resonance: Number(elements.resonance.value) },
  });
});

elements.filterEnvelopeAmount.addEventListener("input", () => {
  elements.filterEnvelopeAmountOutput.textContent =
    `${Math.round(Number(elements.filterEnvelopeAmount.value) * 100)}%`;
  schedulePatch({
    filter: {
      envelopeAmount: Number(elements.filterEnvelopeAmount.value),
    },
  });
});

bindEnvelope(
  elements.filterEnvelope,
  (envelope) => ({ filter: { envelope } }),
);

createOscillators();
elements.address.value = state.endpoint;
