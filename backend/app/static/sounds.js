'use strict';
// The device's own chimes in the browser (v0.1.246): the same notes, the same
// integer arithmetic and so the same samples as meshable/sound/chime.hpp. The
// check scripts on both sides hold the same fingerprints. Nothing is fetched.
(() => {
  const RATE = 16000, ATTACK = 48, DAMP = 128, DECAY = 11, FULL = 1 << 24;
  const GAINS = [0, 2800, 5000, 8900, 15800, 28000];
  const CHIMES = {
    alarm: {soft: 0, notes: [[1319, 130], [1760, 130], [1319, 130], [1760, 130], [1319, 130], [1760, 130], [1319, 200]]},
    message: {soft: 0, notes: [[1175, 100], [1568, 260]]},
    pairing: {soft: 0, notes: [[1319, 90], [0, 50], [1319, 90], [0, 50], [1319, 200]]},
    paired: {soft: 0, notes: [[1047, 80], [1319, 80], [1568, 240]]},
    channel: {soft: 1, notes: [[880, 180]]},
    astray: {soft: 0, notes: [[1568, 140], [1245, 140], [932, 320]]},
    timer: {soft: 0, notes: [[1760, 110], [0, 70], [1760, 110], [0, 250], [1760, 110], [0, 70], [1760, 160]]},
  };
  const gain = percent => GAINS[percent >= 100 ? 5 : Math.trunc((Math.max(0, percent) + 19) / 20)];
  const wave = phase => {
    const x = (phase >>> 16) - 32768;
    return Math.trunc(x * (32768 - Math.abs(x)) / 8192);
  };
  function samples(name, percent) {
    const chime = CHIMES[name], out = [], loud = gain(percent) >> chime.soft;
    for (const [hz, ms] of chime.notes) {
      const length = ms * RATE / 1000, turn = Math.floor(hz * 4294967296 / RATE);
      let phase = 0, level = FULL;
      for (let at = 0; at < length; at++) {
        if (!hz) { out.push(0); continue; }
        const left = length - 1 - at;
        let shape = level >> 9;
        if (at < ATTACK) shape = Math.trunc(shape * at / ATTACK);
        if (left < DAMP) shape = Math.trunc(shape * left / DAMP);
        const raw = Math.trunc(-Math.trunc(wave(phase) / 2) * Math.trunc(shape / 2) / 8192);
        out.push(Math.trunc(raw * loud / 32768));
        phase = (phase + turn) >>> 0;
        level -= level >> DECAY;
      }
    }
    return Int16Array.from(out);
  }
  const box = document.getElementById('sound-player');
  const Audio = window.AudioContext || window.webkitAudioContext;
  if (!box || !Audio) return;  // the words beside each button say it all
  const volume = document.getElementById('sound-volume');
  const label = document.getElementById('sound-volume-text');
  const show = () => { label.textContent = volume.value === '0' ? 'off' : volume.value + '%'; };
  let context, playing;
  for (const button of box.querySelectorAll('button[data-chime]')) {
    button.addEventListener('click', () => {
      if (playing) playing.stop();
      playing = null;
      const pcm = samples(button.dataset.chime, Number(volume.value));
      if (!pcm.some(Boolean)) return;  // off
      context = context || new Audio();
      if (context.state === 'suspended') context.resume();
      const buffer = context.createBuffer(1, pcm.length, RATE);
      buffer.getChannelData(0).set(Float32Array.from(pcm, x => x / 32768));
      playing = context.createBufferSource();
      playing.buffer = buffer;
      playing.connect(context.destination);
      playing.start();
    });
  }
  volume.addEventListener('input', show);
  show();
  box.classList.add('ready');
})();
