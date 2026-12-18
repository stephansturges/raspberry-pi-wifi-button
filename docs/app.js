'use strict';

const $ = id => document.getElementById(id);
const reduced = window.matchMedia('(prefers-reduced-motion: reduce)');
const stations = ['Classical', 'Jazz', 'Holiday'];
const instrument = $('instrument');
const play = $('play');
const touch = $('touch');
const pose = $('pose');
let station = 0;
let sound;
let frames;
let busy = false;

// Only a deliberate tap can create an audio context. The two notes use the
// frequencies and envelope of the radio cue, at a gentler playback level.
function enableAudio() {
  try {
    const Audio = window.AudioContext || window.webkitAudioContext;
    sound ??= new Audio();
    if (sound.state !== 'running') sound.resume().catch(() => {});
  } catch { /* The visual cue also works in a silent browser. */ }
}

function bell() {
  if (sound?.state !== 'running') return;
  const length = Math.round(sound.sampleRate * 0.44);
  const clip = sound.createBuffer(1, length, sound.sampleRate);
  const pcm = clip.getChannelData(0);
  for (let i = 0; i < length; i++) {
    const s = i / sound.sampleRate;
    const t = s < .26 ? s : s - .26;
    if (t >= .18) continue;
    const p = 2 * Math.PI * 659.255 * t;
    const edge = Math.min(1, t / .006, (.18 - t) / .03);
    pcm[i] = .34 * (Math.sin(p) + .43*Math.sin(1.5*p) + .14*Math.sin(3.01*p))
      * edge * Math.exp(-6.85*t);
  }
  const cue = sound.createBufferSource();
  cue.buffer = clip;
  cue.connect(sound.destination);
  cue.start();
}

const file = n => 'assets/hand/' + String(n).padStart(2, '0') + '.webp';
function loadHand() {
  if (frames) return frames;
  const order = [20,10,5,15,2,7,12,17,1,3,4,6,8,9,11,13,14,16,18,19];
  frames = [pose];
  for (const n of reduced.matches ? [20] : order) {
    const img = new Image();
    img.src = file(n);
    frames[n] = img;
  }
  return frames;
}

function swapStation() {
  station = (station+1) % stations.length;
  $('station').textContent = stations[station];
  $('album').src = 'assets/' + stations[station].toLowerCase() + '.svg';
}

function demo() {
  if (busy) return;
  busy = true;
  enableAudio();
  loadHand();
  const travel = reduced.matches ? 0 : 535;
  const ringAt = travel + 2000;
  let previous = 0;
  let rung = false;
  let switched = false;
  let start;
  instrument.classList.add('moving');
  $('play-text').textContent = 'Covering…';
  for (const btn of [play,touch]) btn.setAttribute('aria-disabled','true');

  function tick(now) {
    start ??= now;
    const t = now - start;
    const left = ringAt + 780 + travel - t;
    const position = travel ? Math.min(1, t/travel, Math.max(0, left/travel)) : 1;
    const n = Math.round(20 * position*position * (3 - 2*position));
    if (n !== previous && frames[n]?.naturalWidth) {
      pose.src = file(n);
      previous = n;
    }
    const holding = t >= travel && t < ringAt;
    instrument.classList.toggle('holding', holding);
    if (holding) $('progress').style.strokeDashoffset = 100 - (t-travel)/20;
    if (t >= ringAt && !rung) {
      rung = true;
      if (!document.hidden && left > 0) bell();
      instrument.classList.add('ringing');
      $('play-text').textContent = 'Ding, ding!';
    }
    if (t >= ringAt + 255 && t < ringAt + 780) instrument.classList.add('again');
    if (t >= ringAt + 780) instrument.classList.remove('again','ringing');
    if (t >= ringAt + 440 && !switched) {
      switched = true;
      swapStation();
    }
    if (left > 0) {
      requestAnimationFrame(tick);
    } else {
      pose.src = file(0);
      instrument.classList.remove('moving','ringing','again','holding');
      $('play-text').textContent = 'Play again';
      for (const btn of [play,touch]) btn.removeAttribute('aria-disabled');
      busy = false;
    }
  }
  requestAnimationFrame(tick);
}
touch.disabled = false;
play.hidden = false;
for (const btn of [play,touch]) {
  btn.addEventListener('pointerenter',loadHand,{once:true});
  btn.addEventListener('focus',loadHand,{once:true});
  btn.addEventListener('click',demo);
}

// The one adjustment used by the command. No account, storage or telemetry.
const gain = $('gain');
const copy = $('copy-command');
const copyLabel = copy.querySelector('span');
$('tuner').hidden = copy.hidden = false;
let copyTimer;
function updateGain() {
  $('gain-label').textContent = gain.value + '×';
  $('factor').textContent = gain.value;
  gain.style.setProperty('--fill', (gain.valueAsNumber-.5)*100/1.5 + '%');
  gain.setAttribute('aria-valuetext',gain.value+' times');
  copyLabel.textContent = 'Copy';
}
gain.addEventListener('input',updateGain);
updateGain();
copy.addEventListener('click',async () => {
  clearTimeout(copyTimer);
  const text = $('commands').textContent;
  try {
    await navigator.clipboard.writeText(text);
    copyLabel.textContent = 'Copied!';
  } catch {
    const range = document.createRange();
    range.selectNodeContents($('commands'));
    const selection = window.getSelection();
    selection.removeAllRanges();
    selection.addRange(range);
    copyLabel.textContent = 'Selected';
  }
  copyTimer = setTimeout(()=> {copyLabel.textContent = 'Copy';},2500);
});

// A real instance of wifi_button.c, fed a simulated Wi-Fi link. Keep this
// example at the command's default 1x. The slider changes the install command.
function plot(wb,mode) {
  const hz = 20;
  const button = wb.wb_create(hz);
  if (!button) throw Error('Could not allocate a button');
  const end = mode === 'offline' ? 17 : 7;
  const trace = [];
  let press = -1;
  let ready = -1;
  try {
    // Prime the rolling history. Only draw samples from time 0 onwards.
    for(let i = -24*hz; i <= end*hz; ++i) {
      const t = i/hz;
      const ripple = Math.sin(i*.27)*.49 + Math.sin(i*.72)*.32;
      let strength = -50 + ripple;
      if (mode === 'cover' && t>=1.8 && t<4.6) strength -= 6;
      if (mode === 'walk') strength -= 6*Math.max(0, 1-Math.abs(t-3.5)/3);
      if (mode === 'offline' && t>=2.5) strength = t<4 ? 0 : strength-4;
      const value = Math.round(strength);
      const event = wb.wb_feed(button,t+24,value);
      if (event === 6) press = t;
      if (event === 1) ready = t;
      if (i>=0) trace.push(value);
    }
  } finally { wb.wb_destroy(button); }
  const x = t => Math.round(3+514*t/end);
  const y = db => 60 + (-50 - db)*19;
  const path = trace.map((v,i)=>v ? (trace[i-1]?'L':'M') + x(i/hz)+','+y(v) : '').join('');
  $('trace').setAttribute('d',path);
  const when = press >= 0 ? press : ready;
  $('mark').setAttribute('visibility',when >= 0 ? 'visible':'hidden');
  if (when >= 0) {
    $('mark').setAttribute('transform','translate('+x(when)+' 0)');
    $('mark').querySelector('circle').setAttribute('cy',y(trace[Math.round(when*hz)]));
  }
  if (!reduced.matches && $('trace').animate) {
    const length = $('trace').getTotalLength();
    $('trace').animate([{strokeDasharray:length,strokeDashoffset:length},
                          {strokeDasharray:length,strokeDashoffset:0}],{duration:685,easing:'ease-out'});
  }
  const status = press>=0 ? '1 press' : ready>=0 ? 'Ready again' : 'No press';
  $('verdict').textContent = status;
  $('verdict').classList.toggle('fired',press>=0);
  const explain = {
    cover:'The signal drops and holds. Two seconds later, the button fires at the black dot.',
    walk:'Just as deep, but more gradual. The signal drifts down and back up without a press.',
    offline:'The gap is a lost connection. After the signal returns, the filter spends about 11 seconds relearning the new level.'
  };
  $('caption').textContent = explain[mode];
  $('plot-desc').textContent = status + '. ' + explain[mode];
  for (const choice of document.querySelectorAll('[data-case]'))
    choice.setAttribute('aria-pressed',String(choice.dataset.case === mode));
}

async function startChart() {
  try {
    const response = await fetch('assets/button.wasm');
    if (!response.ok) return;
    const {instance} = await WebAssembly.instantiate(await response.arrayBuffer(),{});
    const wb = instance.exports;
    wb._initialize();
    plot(wb,'cover');
    for (const btn of document.querySelectorAll('[data-case]'))
      btn.addEventListener('click',()=> plot(wb,btn.dataset.case));
    $('plain').hidden = true;
    $('experiment').hidden = false;
  } catch { /* Keep the static explanation when WebAssembly is unavailable. */ }
}
startChart();
