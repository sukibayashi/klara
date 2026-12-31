<div align="center">

<img src="assets/klara-logo.svg" width="112" height="112" alt="Klara Logo" />

# Klara

[简体中文](../README.md) · [繁體中文](README.zh-Hant.md) · [English](../README_EN.md) · [日本語](README.ja.md) · **한국어**

**가볍고 조용한 Windows 사운드 튜닝 & AI 노이즈 제거 도구 · 소리는 맑고 선명하게, 튜닝은 간결하게**

[![Release](https://img.shields.io/github/v/release/sukibayashi/klara?style=flat-square&color=007aff&label=Release)](https://github.com/sukibayashi/klara/releases)
[![Stars](https://img.shields.io/github/stars/sukibayashi/klara?style=flat-square&color=f57c00)](https://github.com/sukibayashi/klara/stargazers)
[![Downloads](https://img.shields.io/github/downloads/sukibayashi/klara/total?style=flat-square&color=1fa955)](https://github.com/sukibayashi/klara/releases)
[![Platform](https://img.shields.io/badge/Platform-Windows%2010%2F11%20x64-475569?style=flat-square)](#빠른-시작)
[![GPU](https://img.shields.io/badge/Idle%20GPU-0%25%20%7C%20~12%20MB%20RAM-10b981?style=flat-square)](#핵심-기능)

[공식 웹사이트](https://sukibayashi.github.io/klara/) · [최신 버전 다운로드](https://github.com/sukibayashi/klara/releases/latest) · [스크린샷](#스크린샷) · [마이크 3단계 가이드](#우측-ai-마이크-설정-가이드vb-audio-virtual-cable) · [기술 사양](#기술-사양파워-유저--개발자용) · [후원하기](#개발-후원하기)

<br/>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/ko/hero-dark.webp" />
  <source media="(prefers-color-scheme: light)" srcset="assets/ko/hero-light.webp" />
  <img src="assets/ko/hero-light.webp" width="96%" alt="Klara 메인 UI" />
</picture>

</div>

---

## 핵심 기능

- **설치 한 번으로 단독 실행**: 다른 EQ 프로그램 없이 단독 작동합니다. 헤드폰과 스피커마다 설정을 따로 기억하며, 원할 때 언제든 순정 상태로 깔끔하게 복원할 수 있습니다.
- **내 귀에 맞춰 완성하는 맞춤 튜닝**: 주파수 지식이 없어도 됩니다. 5,000종 이상의 헤드폰 모델을 검색해 바로 적용하거나, 간단한 청감 테스트만으로 내 귀에 가장 편안한 소리를 찾아줍니다.
- **AI 노이즈 제거, 선명한 목소리만**: 키보드 소리, 팬 소음, 빈 방 울림을 실시간으로 걸러내며 게임 중에는 초경량 모드로 자동 전환해 프레임을 지켜줍니다. 자연스러운 보이스 보정과 장치 재연결까지 지원합니다.
- **트레이 한 번 클릭으로 사운드 제어**: 아이콘을 한 번 클릭하면 부드럽게 열려 헤드폰·스피커 전환, 프리셋 변경, 마이크 음소거(물방울 알림음), 휠 1% 볼륨 조절을 한 번에 끝냅니다(대기 GPU 0%).
- **게임할 땐 발소리, 끝나면 하이파이 음악**: 인기 FPS 12종 원클릭 체크리스트 내장(Apex / 오버워치 전용 프리셋 자동 매칭). 게임 실행 시 자동 전환, 종료 시 일상 음악으로 즉시 복귀합니다.
- **전체 화면 게임에서도 원터치 제어**: 바탕화면으로 나가지 않고 단축키로 음소거와 사운드 모드를 즉시 전환하며, 은은한 알림음과 함께 안티치트에도 안전합니다.

---

## 스크린샷

<table>
  <tr>
    <td width="38%" align="center">
      <img src="assets/ko/feature-flyout.webp" alt="트레이 팝업" /><br/>
      <b>트레이 팝업 (원클릭 출력 전환 · 음소거 · 볼륨)</b>
    </td>
    <td width="62%" align="center">
      <img src="assets/ko/feature-autogame.webp" alt="게임 자동 EQ 전환" /><br/>
      <b>게임 자동 EQ 전환 (인기 FPS 12종 체크 & 게임별 전용 EQ)</b>
    </td>
  </tr>
</table>

---

## 빠른 시작

1. **[공식 웹사이트](https://sukibayashi.github.io/klara/)** 또는 **[GitHub Releases](https://github.com/sukibayashi/klara/releases/latest)**에서 다운로드하세요:
   - **설치 버전(추천)**: `Klara_v1.4.6_Setup.exe`를 실행해 원클릭 설치(Windows 설정에서 무손실 제거 지원).
   - **포터블 ZIP 버전**: `Klara_v1.4.6_Win64.zip` 압축 해제 후 **`Klara.exe`** 실행.
2. 좌측 상단 **`Klara 엔진 설치`**에서 사용 중인 출력 장치를 선택하면 시스템 튜닝이 바로 적용됩니다.

---

## 우측 AI 마이크 설정 가이드 (VB-Audio Virtual Cable)

좌측 헤드폰·스피커 튜닝은 **바로 작동합니다**. 우측 AI 노이즈 제거와 키보드 필터를 Discord나 게임에 연결하려면 무료 가상 케이블을 3단계로 설치하세요:

<p align="center">
  <img src="assets/ko/guide-vbcable.webp" width="760" alt="Klara VB-Audio Virtual Cable 설정 안내" />
</p>

1. **가상 케이블 설치**: [VB-Audio Virtual Cable 공식 사이트](https://vb-audio.com/Cable/)에서 무료 ZIP을 내려받아 압축 해제 후 **`VBCABLE_Setup_x64.exe`** 우클릭 → **관리자 권한으로 실행** → **Install Driver** → PC 1회 재부팅.
2. **Klara 우측 연결 (위 그림 ① ②)**: ① '입력'에 실제 마이크, ② '가상 출력'에 **`CABLE Input (VB-Audio Virtual Cable)`** 선택 후 '시작' 클릭.
3. **Discord / 게임에서 가상 마이크 선택**: 입력 장치를 **`CABLE Output (VB-Audio Virtual Cable)`**로 지정하면 완료!

---

## 기술 사양 (파워 유저 · 개발자용)

<details>
<summary>아키텍처, DSP 파이프라인 및 안티치트 설계 펼치기</summary>

| 항목 | 기술 상세 |
| :--- | :--- |
| **오디오 엔진** | 네이티브 `C++20`, 독립 64비트 배정밀도 바이쿼드 Windows APO(`KlaraEngine.dll`), 6 ms 무잡음 핫 리로드, Equalizer APO 불필요, 레지스트리 백업 및 무손실 복원. |
| **AI 마이크 파이프라인** | `DeepFilterNet3` 48 kHz(게임 중 초경량 `RNNoise` 자동 전환) + 서브밴드 키보드 과도음 억제 + 300 ms 멀티밴드 울림 제거 + 양방향 2D 음색 패드 + 고음 차단 노이즈 마이크 + WASAPI USB/블루투스 600 ms 자동 재연결. |
| **그래픽 및 자원** | 트레이 팝업은 순수 CPU `Direct2D / DirectWrite` 100 Hz 렌더링(`GPU 0%`); 메인 창 숨김·최소화 시 `DX11` VRAM 자동 해제(대기 메모리 `~12 MB`). |
| **안티치트 및 단축키** | 네이티브 `RegisterHotKey`(키보드 훅 없음 · Shift/Ctrl 허용) + 패시브 `SetWinEventHook` 감지 — 커널 드라이버·DLL 주입·`OpenProcess` 없음. |
| **맞춤 튜닝 및 빌드** | 멀티노드 `jsDelivr` CDN 5,000+ AutoEq 조회, 6밴드 계단식 순음 검사 + 등라우도 5라운드 음악 A/B 블라인드 튜닝; GitHub Actions 공개 빌드 & `SHA256SUMS.txt`. |

</details>

---

## 개발 후원하기

- **Ko-fi**: [ko-fi.com/panpanda318](https://ko-fi.com/panpanda318)
- **Afdian**: [ifdian.net/a/panpanda318](https://ifdian.net/a/panpanda318)
