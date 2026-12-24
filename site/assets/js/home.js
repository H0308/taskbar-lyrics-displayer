// 首页交互模块：
// 1. 首屏拟真 Windows 11 任务栏体验器（四模式、三曲目、逐字推进、星尘、频谱与媒体卡片）
// 2. 四种展示模式实机截图切换
// 3. Bento 卡片静音微录屏切换与视口内自动播放控制
(function () {
  'use strict';

  const reduceMotion = matchMedia('(prefers-reduced-motion: reduce)').matches;

  /* =========================================================================
     1. 交互式 Windows 11 任务栏体验器
     ========================================================================= */
  const desktop = document.getElementById('demoDesktop');
  if (desktop) {
    const TRACKS = [
      {
        title: '微风里的晴天',
        artist: '林夕夜 · 城市晚风',
        source: 'QQ 音乐',
        duration: 248,
        accentDark: '#60cdff',
        accentLight: '#0067c0',
        glow: 'rgba(96, 205, 255, 0.28)',
        cover: 'linear-gradient(135deg, #0b3c6f, #2076c7 58%, #6ad1ff)',
        lines: [
          { main: '晚风拂过窗口的微光', sub: '把整个夏夜轻轻点亮', ms: 4600 },
          { main: '把整个夏夜轻轻点亮', sub: '耳机里流淌着熟悉的旋律', ms: 4600 },
          { main: '让音乐静静融入桌面', sub: '晚风拂过窗口的微光', ms: 4800 }
        ]
      },
      {
        title: 'Midnight Horizon',
        artist: 'Avery Lin · Daylight',
        source: 'Spotify',
        duration: 214,
        accentDark: '#8dc6ff',
        accentLight: '#1d56c4',
        glow: 'rgba(108, 152, 255, 0.28)',
        cover: 'linear-gradient(135deg, #1b2458, #3d56b2 56%, #7eb8ff)',
        lines: [
          { main: 'Chasing the quiet glow through midnight rain', sub: '穿过寂静夜雨追逐微光', ms: 5000 },
          { main: 'Every soft note finds a place to stay', sub: '每个轻柔音符都找到归处', ms: 4800 },
          { main: 'Hold onto the rhythm till the morning breaks', sub: '守住这段节拍直到天明', ms: 5200 }
        ]
      },
      {
        title: '月明かりの夜',
        artist: '水瀬 葵 · 宵月',
        source: '网易云音乐',
        duration: 236,
        accentDark: '#7dd3fc',
        accentLight: '#0284c7',
        glow: 'rgba(125, 211, 252, 0.26)',
        cover: 'linear-gradient(135deg, #1d2d50, #3f5e96 55%, #9bd5f7)',
        lines: [
          { main: '静かな夜にメロディが響く', sub: 'shizuka na yoru ni merodi ga hibiku', ms: 5000 },
          { main: '窓辺の風が季節を運ぶ', sub: 'madobe no kaze ga kisetsu o hakobu', ms: 4800 },
          { main: '君と聴いた歌は今もここに', sub: 'kimi to kiita uta wa ima mo koko ni', ms: 5000 }
        ]
      }
    ];

    const MODE_LABELS = {
      embedded: '内嵌任务栏 · 融入系统空白区',
      immersive: '沉浸模式 · 居中歌词与控制中心',
      dock: '顶部 Dock · 独立 AppBar 工作区',
      floating: '桌面悬浮 · 不依赖系统任务栏'
    };

    const modeButtons = Array.from(document.querySelectorAll('[data-demo-mode]'));
    const stardustBtn = document.getElementById('demoToggleStardust');
    const spectrumBtn = document.getElementById('demoToggleSpectrum');
    const cardBtn = document.getElementById('demoToggleCard');
    const nextTrackBtn = document.getElementById('demoNextTrack');
    const modeBadgeText = document.getElementById('demoModeBadgeText');

    // 同步多处展示位（内嵌/沉浸槽、Dock 栏、悬浮条、媒体卡片）
    const titleEls = Array.from(document.querySelectorAll('[data-demo-title]'));
    const artistEls = Array.from(document.querySelectorAll('[data-demo-artist]'));
    const sourceEl = document.getElementById('demoCardSource');
    const mainBaseEls = Array.from(document.querySelectorAll('[data-demo-lyric-base]'));
    const mainFillEls = Array.from(document.querySelectorAll('[data-demo-lyric-fill]'));
    const subEls = Array.from(document.querySelectorAll('[data-demo-lyric-sub]'));
    const lyricWraps = Array.from(document.querySelectorAll('.demo-lyric-main-wrap'));
    const spectrumGroups = Array.from(document.querySelectorAll('.demo-spectrum'));
    const wavePaths = Array.from(document.querySelectorAll('[data-demo-wave-path]'));
    const playToggleBtns = Array.from(document.querySelectorAll('[data-demo-play]'));
    const nextBtns = Array.from(document.querySelectorAll('[data-demo-next]'));
    const prevBtns = Array.from(document.querySelectorAll('[data-demo-prev]'));
    const coverBtns = Array.from(document.querySelectorAll('[data-demo-cover]'));
    const cardCurTime = document.getElementById('demoCardCur');
    const cardDurTime = document.getElementById('demoCardDur');
    const cardProgress = document.getElementById('demoCardProgress');
    const clockTimeEl = document.getElementById('demoClockTime');
    const clockDateEl = document.getElementById('demoClockDate');
    const sysCpuEl = document.getElementById('demoSysCpu');
    const sysNetEl = document.getElementById('demoSysNet');

    let trackIdx = 0;
    let lineIdx = 0;
    let playing = !reduceMotion;
    let lineElapsed = reduceMotion ? 2600 : 0;
    let songElapsed = 68;
    let lastTs = 0;
    let inViewport = true;
    let rafId = 0;

    function fmtTime(sec) {
      const s = Math.max(0, Math.floor(sec));
      return `${Math.floor(s / 60)}:${String(s % 60).padStart(2, '0')}`;
    }

    function updateClock() {
      if (!clockTimeEl || !clockDateEl) return;
      const now = new Date();
      clockTimeEl.textContent = `${String(now.getHours()).padStart(2, '0')}:${String(now.getMinutes()).padStart(2, '0')}`;
      clockDateEl.textContent = `${now.getFullYear()}/${now.getMonth() + 1}/${now.getDate()}`;
    }
    updateClock();
    setInterval(updateClock, 30000);

    function applyTrackTheme() {
      const t = TRACKS[trackIdx];
      const isLight = document.documentElement.dataset.theme === 'light';
      desktop.style.setProperty('--track-accent', isLight ? t.accentLight : t.accentDark);
      desktop.style.setProperty('--track-glow', t.glow);
      desktop.style.setProperty('--cover-bg', t.cover);
    }

    function renderTrackMeta() {
      const t = TRACKS[trackIdx];
      applyTrackTheme();
      titleEls.forEach(el => { el.textContent = t.title; });
      artistEls.forEach(el => { el.textContent = t.artist; });
      if (sourceEl) sourceEl.textContent = t.source;
      if (cardDurTime) cardDurTime.textContent = fmtTime(t.duration);
      renderLyricLine();
      renderProgress();
    }

    function renderLyricLine() {
      const line = TRACKS[trackIdx].lines[lineIdx];
      mainBaseEls.forEach(el => { el.textContent = line.main; });
      mainFillEls.forEach(el => { el.textContent = line.main; });
      subEls.forEach(el => { el.textContent = line.sub; });
    }

    function renderProgress() {
      const t = TRACKS[trackIdx];
      const pct = Math.min(100, (songElapsed / t.duration) * 100);
      if (cardCurTime) cardCurTime.textContent = fmtTime(songElapsed);
      if (cardProgress) cardProgress.style.setProperty('--track-progress', `${pct.toFixed(1)}%`);
    }

    function syncPlayButtons() {
      playToggleBtns.forEach(btn => {
        btn.setAttribute('aria-label', playing ? '暂停演示' : '继续演示');
        btn.title = playing ? '暂停演示' : '继续演示';
        btn.innerHTML = playing
          ? '<svg viewBox="0 0 24 24" fill="currentColor" aria-hidden="true"><rect x="6" y="5" width="4" height="14" rx="1"/><rect x="14" y="5" width="4" height="14" rx="1"/></svg>'
          : '<svg viewBox="0 0 24 24" fill="currentColor" aria-hidden="true"><path d="M8 5.5a1 1 0 0 1 1.5-.86l9.5 6a1 1 0 0 1 0 1.72l-9.5 6A1 1 0 0 1 8 17.5z"/></svg>';
      });
    }

    function renderSpectrumFrame(timeSec) {
      const amp = playing ? 1 : 0.16;
      const bars = [];
      for (let i = 0; i < 12; i++) {
        const envelope = 0.48 + 0.52 * Math.sin(((i + 0.5) / 12) * Math.PI);
        const wave =
          Math.sin(timeSec * 3.8 + i * 0.72) * 0.34 +
          Math.sin(timeSec * 6.4 - i * 1.15) * 0.24 +
          0.54;
        const h = Math.max(14, Math.min(96, wave * envelope * 92 * amp + (playing ? 10 : 12)));
        bars.push(h);
      }

      spectrumGroups.forEach(group => {
        const children = group.children;
        for (let i = 0; i < children.length && i < bars.length; i++) {
          children[i].style.height = `${bars[i].toFixed(0)}%`;
        }
      });

      if (wavePaths.length) {
        const w = 78;
        const h = 26;
        const pts = [];
        for (let i = 0; i <= 12; i++) {
          const x = (i / 12) * w;
          const v = i === 0 || i === 12 ? 0.12 : (bars[i - 1] / 100);
          const y = h - 2 - v * (h - 6);
          pts.push([x, y]);
        }
        let d = `M 0 ${h} L ${pts[0][0].toFixed(1)} ${pts[0][1].toFixed(1)}`;
        for (let i = 1; i < pts.length; i++) {
          const cx = ((pts[i - 1][0] + pts[i][0]) / 2).toFixed(1);
          d += ` Q ${pts[i - 1][0].toFixed(1)} ${pts[i - 1][1].toFixed(1)} ${cx} ${((pts[i - 1][1] + pts[i][1]) / 2).toFixed(1)}`;
        }
        d += ` L ${w} ${h} Z`;
        wavePaths.forEach(path => path.setAttribute('d', d));
      }
    }

    function stepTrack(delta) {
      const len = TRACKS.length;
      trackIdx = (trackIdx + delta + len) % len;
      lineIdx = 0;
      lineElapsed = reduceMotion ? 2600 : 0;
      songElapsed = 42 + trackIdx * 24;
      renderTrackMeta();
    }

    function setMode(mode) {
      desktop.dataset.mode = mode;
      if (modeBadgeText && MODE_LABELS[mode]) {
        modeBadgeText.textContent = MODE_LABELS[mode];
      }
      modeButtons.forEach(btn => {
        btn.setAttribute('aria-pressed', String(btn.dataset.demoMode === mode));
      });
    }

    modeButtons.forEach(btn => {
      btn.addEventListener('click', () => setMode(btn.dataset.demoMode));
    });

    if (stardustBtn) {
      stardustBtn.addEventListener('click', () => {
        const on = desktop.dataset.stardust !== 'on';
        desktop.dataset.stardust = on ? 'on' : 'off';
        stardustBtn.setAttribute('aria-pressed', String(on));
      });
    }

    if (spectrumBtn) {
      spectrumBtn.addEventListener('click', () => {
        const wave = desktop.dataset.spectrum !== 'wave';
        desktop.dataset.spectrum = wave ? 'wave' : 'bars';
        spectrumBtn.setAttribute('aria-pressed', String(wave));
      });
    }

    function toggleCard() {
      const open = desktop.dataset.card !== 'open';
      desktop.dataset.card = open ? 'open' : 'closed';
      if (cardBtn) cardBtn.setAttribute('aria-pressed', String(open));
    }
    if (cardBtn) cardBtn.addEventListener('click', toggleCard);
    coverBtns.forEach(btn => btn.addEventListener('click', toggleCard));

    if (nextTrackBtn) nextTrackBtn.addEventListener('click', () => stepTrack(1));
    nextBtns.forEach(btn => btn.addEventListener('click', () => stepTrack(1)));
    prevBtns.forEach(btn => btn.addEventListener('click', () => stepTrack(-1)));

    playToggleBtns.forEach(btn => {
      btn.addEventListener('click', () => {
        playing = !playing;
        syncPlayButtons();
        if (playing && !rafId && !reduceMotion) {
          lastTs = 0;
          rafId = requestAnimationFrame(loop);
        } else if (!playing) {
          renderSpectrumFrame(performance.now() / 1000);
        }
      });
    });

    // 监听主题切换以同步体验器强调色
    new MutationObserver(applyTrackTheme).observe(document.documentElement, {
      attributes: true,
      attributeFilter: ['data-theme']
    });

    let lastSysTick = 0;
    function loop(ts) {
      if (!inViewport || document.hidden || reduceMotion) {
        rafId = 0;
        return;
      }
      if (!lastTs) lastTs = ts;
      const dt = Math.min(ts - lastTs, 80);
      lastTs = ts;

      const t = TRACKS[trackIdx];
      const line = t.lines[lineIdx];

      if (playing) {
        lineElapsed += dt;
        songElapsed += dt / 1000;
        if (songElapsed >= t.duration) songElapsed = 0;
        if (lineElapsed >= line.ms) {
          lineElapsed = 0;
          lineIdx = (lineIdx + 1) % t.lines.length;
          renderLyricLine();
        }
      }

      const pct = Math.min(100, (lineElapsed / line.ms) * 100);
      lyricWraps.forEach(w => w.style.setProperty('--karaoke', `${pct.toFixed(2)}%`));
      renderProgress();
      renderSpectrumFrame(ts / 1000);

      if (ts - lastSysTick > 1800) {
        lastSysTick = ts;
        if (sysCpuEl) sysCpuEl.textContent = `${11 + Math.floor(Math.sin(ts / 2100) * 4 + 4)}%`;
        if (sysNetEl) sysNetEl.textContent = `${96 + Math.floor(Math.cos(ts / 1700) * 32 + 32)} KB/s`;
      }

      rafId = requestAnimationFrame(loop);
    }

    renderTrackMeta();
    syncPlayButtons();
    lyricWraps.forEach(w => w.style.setProperty('--karaoke', reduceMotion ? '62%' : '18%'));
    renderSpectrumFrame(1.4);

    if (!reduceMotion) {
      const stageObserver = new IntersectionObserver(entries => {
        inViewport = entries[0].isIntersecting;
        if (inViewport && !document.hidden && !rafId) {
          lastTs = 0;
          rafId = requestAnimationFrame(loop);
        }
      }, { threshold: 0.05 });
      stageObserver.observe(desktop);

      document.addEventListener('visibilitychange', () => {
        if (!document.hidden && inViewport && !rafId) {
          lastTs = 0;
          rafId = requestAnimationFrame(loop);
        }
      });
    }
  }

  /* =========================================================================
     2. 四种展示模式实机舞台切换
     ========================================================================= */
  const modeStageButtons = Array.from(document.querySelectorAll('[data-stage-mode]'));
  const modeStageMedia = document.getElementById('modeStageMedia');
  const modeStageImg = document.getElementById('modeStageImg');
  const modeStageDetail = document.getElementById('modeStageDetail');
  const modeStageTitle = document.getElementById('modeStageTitle');
  const modeStageDesc = document.getElementById('modeStageDesc');

  if (modeStageButtons.length && modeStageImg) {
    const MODE_ITEMS = {
      embedded: {
        src: 'assets/media/desktop.png',
        alt: '内嵌模式：歌词、专辑封面、音频频谱与资源监视原生融入 Windows 11 任务栏',
        title: '内嵌任务栏模式',
        desc: '贴近 Windows 11 原生视觉，自动识别任务栏安全空闲区并避开系统按钮与小组件，支持上、下、左、右四边布局与竖排歌词。',
        detail: true
      },
      immersive: {
        src: 'assets/media/immersive.png',
        alt: '沉浸模式：覆盖整条任务栏并居中显示歌词与完整控制中心',
        title: '沉浸模式控制中心',
        desc: '覆盖整条任务栏并居中呈现歌词、播放控制、伴听宠物与频谱；鼠标停留在控件以外时自动淡出，随时把空间还给系统任务栏。',
        detail: false
      },
      dockTop: {
        src: 'assets/media/dock-top.png',
        alt: '顶部 Dock 模式：通过 Windows AppBar 在屏幕顶部独立停靠歌词、频谱与系统监控栏',
        title: '顶部 Dock 工作区',
        desc: '通过 Windows AppBar 协议协商独立工作区，不依赖系统任务栏，最大化窗口也不会遮挡歌词、频谱与系统资源监控。',
        detail: false
      },
      dockBottom: {
        src: 'assets/media/dock-bottom.png',
        alt: '底部 Dock 模式：屏幕底部的独立歌词与资源监控栏',
        title: '底部 Dock 工作区',
        desc: '将独立的音乐工作区停靠在屏幕底部，可与多显示器独立配置搭配使用，每台屏幕保持各自顺手的形态。',
        detail: false
      },
      floating: {
        src: 'assets/img/feature-toast.png',
        alt: '桌面悬浮与切歌浮窗：半透明磨砂切歌浮窗与可自由叠加的动态背景效果',
        title: '桌面悬浮与切歌浮窗',
        desc: '不依赖任务栏，支持透明歌词条、贴边折叠为灵动岛的胶囊，以及支持景深模糊、弹簧滚动与点击跳转进度的多行歌词面板；切歌浮窗支持六方位停靠、倒计时进度条与可选悬停切歌控制。',
        detail: false
      }
    };

    let stageSeq = 0;
    modeStageButtons.forEach(btn => {
      btn.addEventListener('click', async () => {
        const key = btn.dataset.stageMode;
        const item = MODE_ITEMS[key];
        if (!item) return;
        const seq = ++stageSeq;
        modeStageButtons.forEach(b => b.setAttribute('aria-pressed', String(b === btn)));
        modeStageMedia.classList.add('is-swapping');

        const loader = new Image();
        loader.src = item.src;
        try {
          await loader.decode();
        } catch {
          // 忽略解码异常，直接回退赋值
        }
        if (seq !== stageSeq) return;
        modeStageImg.src = item.src;
        modeStageImg.alt = item.alt;
        if (modeStageTitle) modeStageTitle.textContent = item.title;
        if (modeStageDesc) modeStageDesc.textContent = item.desc;
        if (modeStageDetail) modeStageDetail.hidden = !item.detail;
        modeStageMedia.classList.remove('is-swapping');
      });
    });
  }

  /* =========================================================================
     3. Bento 歌词特效静音微录屏切换
     ========================================================================= */
  const clipVideo = document.getElementById('bentoLyricVideo');
  const clipButtons = Array.from(document.querySelectorAll('[data-clip]'));
  const clipToggleBtn = document.getElementById('bentoVideoToggle');

  if (clipVideo && clipButtons.length) {
    const CLIPS = {
      lyrics: { src: 'assets/media/lyrics.mp4', label: '逐字高亮与双行歌词录屏' },
      stardust: { src: 'assets/media/stardust.mp4', label: '星尘跟唱粒子特效录屏' },
      underline: { src: 'assets/media/underline.mp4', label: '笔触下划线特效录屏' },
      translation: { src: 'assets/media/translation.mp4', label: '外文原文与中文翻译录屏' }
    };

    let userPaused = reduceMotion;
    let videoVisible = false;

    function syncVideoToggleLabel() {
      if (!clipToggleBtn) return;
      clipToggleBtn.textContent = clipVideo.paused ? '播放演示' : '暂停';
    }

    function tryPlayClip() {
      if (userPaused || !videoVisible || document.hidden) return;
      clipVideo.muted = true;
      clipVideo.play().catch(() => {});
    }

    clipVideo.addEventListener('play', syncVideoToggleLabel);
    clipVideo.addEventListener('pause', syncVideoToggleLabel);

    clipButtons.forEach(btn => {
      btn.addEventListener('click', () => {
        if (btn.getAttribute('aria-pressed') === 'true') return;
        const clip = CLIPS[btn.dataset.clip];
        if (!clip) return;
        clipButtons.forEach(b => b.setAttribute('aria-pressed', String(b === btn)));
        clipVideo.pause();
        clipVideo.src = clip.src;
        clipVideo.setAttribute('aria-label', clip.label);
        clipVideo.load();
        userPaused = false;
        clipVideo.addEventListener('loadeddata', () => {
          if (!reduceMotion) tryPlayClip();
        }, { once: true });
      });
    });

    if (clipToggleBtn) {
      clipToggleBtn.addEventListener('click', () => {
        if (clipVideo.paused) {
          userPaused = false;
          clipVideo.muted = true;
          clipVideo.play().catch(() => {});
        } else {
          userPaused = true;
          clipVideo.pause();
        }
      });
    }

    const clipObserver = new IntersectionObserver(entries => {
      videoVisible = entries[0].isIntersecting;
      if (videoVisible) tryPlayClip();
      else clipVideo.pause();
    }, { threshold: 0.25 });
    clipObserver.observe(clipVideo);

    document.addEventListener('visibilitychange', () => {
      if (document.hidden) clipVideo.pause();
      else tryPlayClip();
    });

    syncVideoToggleLabel();
  }
})();
