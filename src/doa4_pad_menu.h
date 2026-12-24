// The pad's side of the Esc menu, apart from the app: when the Guide button opens or closes the menu, and how the
// pad's buttons and left stick become menu navigation and tab steps. No SDK, no ImGui, host-tested
// (tests/host/pad_menu_host_test.cpp). The app (Task 8) feeds it from its 16 ms pad poll, one GuideWatch per slot.
#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace doa4::pad_menu {

// Button bits of the pad state, with XInput's values (XINPUT_GAMEPAD_*; the SDK's rex::hid::PadButton in
// include/rex/hid/pad.h has the same ones). Plain numbers, so this header needs no SDK.
constexpr uint16_t kDpadUp = 0x0001;
constexpr uint16_t kDpadDown = 0x0002;
constexpr uint16_t kDpadLeft = 0x0004;
constexpr uint16_t kDpadRight = 0x0008;
constexpr uint16_t kLB = 0x0100;  // left shoulder
constexpr uint16_t kRB = 0x0200;  // right shoulder
constexpr uint16_t kBack = 0x0020;  // Xbox Back / View; SDL maps Share / Create, Minus and Select to it
constexpr uint16_t kGuide = 0x0400;
constexpr uint16_t kA = 0x1000;
constexpr uint16_t kB = 0x2000;

// A left stick value past this, in a direction, counts as that direction (strict: 16384 itself does not).
constexpr int kStickThreshold = 16384;

// One per pad slot. Step is called once per poll.
class GuideWatch {
 public:
  // true on a press edge seen with focus; a press that began without focus is spent (no toggle until released).
  // A release re-arms, with focus or without. The first Step counts as following a "down": a Guide held when the
  // watch is made (at start-up, at plug-in) never toggles until it has been released.
  bool Step(bool guide_down, bool has_focus);

 private:
  bool armed_ = false;  // the next down Step is a fresh press; false at the start (HK42)
};

// The menu keys the pad feeds: A, B, the D-pad or the left stick. LB and RB are never among them (they step tabs).
enum class Nav { kActivate, kCancel, kUp, kDown, kLeft, kRight };

struct PadSample {
  uint16_t buttons;
  int16_t lx, ly;  // XInput's left stick; ly is positive upwards
};

struct NavEvent {
  Nav key;
  bool down;
};

// Turns pad samples into key down / up events for the menu (ImGui repeats a held key itself, so a held key is one
// down). Up = D-pad Up or ly > 16384, Down = D-pad Down or ly < -16384, Left = D-pad Left or lx < -16384,
// Right = D-pad Right or lx > 16384, Activate = A, Cancel = B. The D-pad and the stick in one direction are one key;
// opposite directions are both down.
class NavFeed {
 public:
  // One event per key whose state changed since the last Step, in Nav's order (downs and ups mixed by that order).
  std::vector<NavEvent> Step(const PadSample& now);   // edges only; stick past 16384 counts as the direction
  // An up for every key fed down, in Nav's order; feeding is off until Step again, which starts from "nothing fed",
  // so a key held across Stop is fed down again.
  std::vector<NavEvent> Stop();                        // an up for every key fed down; feeding is off until Step again

 private:
  PadSample last_{};  // the sample fed last; all zero (nothing down) before the first Step and after Stop
};

// HK45: whether `s` holds any key NavFeed feeds, by NavFeed's rules (A, B, the D-pad, the left stick strictly past
// +-16384). LB, RB and Guide are not among them. After a pad listen ends, the menu keeps feeding stopped until a sample
// where this is false, so the button just assigned is not also fed to the menu.
bool AnyNavKeyDown(const PadSample& s);

// The pad's way to Quit Game and back, and its B in the quit confirm (HK67, HK68, HK69, HK77). Directions are
// NavFeed's: the D-pad bit or the left stick strictly past +-16384, the two one key. A press is a key down in this
// Step's sample and up in the previous Step's (all up before the first Step and after Reset).
// - Confirm closed: a Right press with the highlight on the Online tab button jumps to Quit Game; a Left press with it
//   on Quit Game jumps back to the Online tab button. At most one jump per Step.
// - A jump's direction is withheld from `feed` (the D-pad bit cleared; lx set to 0 when the stick is past the threshold
//   that way) from the jump's Step until a Step where that direction is up.
// - Confirm open: never a jump; a B press cancels the confirm, and B is withheld from `feed` until a Step where B is
//   up. A B press with the confirm closed changes nothing.
// - Everything else in `feed` equals the sample.
enum class Spot { kOther, kOnlineTab, kQuitGame };  // where ImGui's highlight is after this frame's draw
enum class Jump { kNone, kToQuitGame, kToOnlineTab };
struct QuitNavOut {
  Jump jump = Jump::kNone;
  bool cancel_confirm = false;  // a B press while the confirm is open
  PadSample feed{};             // what NavFeed::Step gets this frame
};
class QuitNav {
 public:
  QuitNavOut Step(Spot highlight, bool confirm_open, const PadSample& now);
  void Reset();  // with every NavFeed::Stop: the next Step starts from "nothing down"

 private:
  PadSample last_{};             // the previous Step's sample; all zero before the first Step and after Reset
  bool hold_right_ = false;      // Right withheld from feed until a Step with Right up (HK68)
  bool hold_left_ = false;       // Left withheld, the same
  bool hold_b_ = false;          // B withheld until a Step with B up (HK67)
};

// HK45 on every route (Task 8 fix round 1): the menu's per-frame decision around a pad remap listen. A listen's last
// press (the button just assigned) is never fed to the menu and never steps a tab, whether a pad drove the menu
// before (opened by pad) or the press itself would make a pad drive it (opened by Escape or the keyboard's Guide key).
struct PadFrameIn {
  bool listening = false;    // a Controls row listens on a pad this frame (after the frame's PollPadListen)
  bool driving = false;      // a pad drove the menu before this frame
  bool claim_press = false;  // no pad drives yet and one pressed a menu key from none this frame
  bool has_sample = false;   // a sample of the pad that drives (or would drive) this frame; false: busy or unplugged
  bool any_nav_down = false;  // AnyNavKeyDown of that sample
};
struct PadFrameOut {
  bool claim = false;     // the pressing pad drives the menu from now on (never while a listen runs)
  bool stop = false;      // NavFeed::Stop (a listen runs on the driving pad's menu)
  bool step = false;      // NavFeed::Step with the sample
  bool tab_step = false;  // TabStep may select a tab
};
class ListenGuard {
 public:
  // Once per drawn frame, whether or not a pad drives. The listen's end is tracked on every frame. After it, feeding
  // stays off until a driving sample with no nav key down, and the first driving sample after it steps no tab. A frame
  // with no driving pad and no listen ending lifts the hold: a later claim needs a press from no menu key, which the
  // assigned button (still held, or released) cannot give.
  PadFrameOut Step(const PadFrameIn& in);

 private:
  bool was_listening_ = false;
  bool hold_ = false;      // no Step until a sample with no nav key down
  bool skip_tab_ = false;  // the next driving sample steps no tab
};

// LB / RB edges -> -1 / +1 (the caller selects that tab); never fed to ImGui (old C4). Both edges in one sample give 0;
// a held button gives one step.
int TabStep(uint16_t prev_buttons, uint16_t now_buttons);
// HK10: wraps, for any delta and any current; count <= 0 gives 0.
int NextTab(int current, int count, int delta);

// The test switch DOA4_TEST_GUIDE=a,n,o,m (HK13, HK48): the Guide inject is on for session frames [a, a+n), and a
// synthetic Guide edge on slot 0 comes at frames o and o+m.
struct TestGuide {
  int32_t inject_at = 0, inject_for = 0, toggle_at = 0, toggle_after = 0;
};
// Four decimal integers >= 0 separated by commas (digits only: no sign, no space), each within int32_t, with n > 0 and
// m > 0, and nothing else; anything else is nullopt.
std::optional<TestGuide> ParseTestGuide(std::string_view text);

enum class Inject { kUnchanged, kOn, kOff };
struct TestGuideStep {
  Inject inject = Inject::kUnchanged;
  bool toggle = false;
};
// HK47's crossing rule: the app steps it from a 16 ms poll, so frames jump or repeat between Steps, and an event fires
// at the FIRST Step whose frame is >= its frame, once (equality is never needed).
// - The inject goes on at the first Step with a <= frame < a+n, and off at the first Step with frame >= a+n after it was
//   on. A Step that jumps from below a to >= a+n gives neither, and the inject never goes on afterwards.
// - A toggle at the first Step with frame >= o and one at the first with frame >= o+m; at most one per Step (a jump
//   past both gives the second at the next Step).
class TestGuideSchedule {
 public:
  explicit TestGuideSchedule(const TestGuide& g) : g_(g) {}
  TestGuideStep Step(int32_t frame);

 private:
  enum class Phase { kBefore, kOn, kDone };
  TestGuide g_;
  Phase phase_ = Phase::kBefore;
  int toggles_ = 0;  // toggles given so far (0, 1 or 2)
};

// Fix 1 (I2): a pad press that closes the menu (A on Close or on any control that closes it, the Guide button) is
// still down when the menu goes, and the guest would see it as a fresh press. The slot whose press closed the menu
// stays neutral to the guest (every button, trigger and stick zero) until all of that slot's buttons are up, at most
// kCloseHoldTicks pad polls (the app's 16 ms PadTick: about 2 s). A close by the keyboard or the mouse holds nothing.
// One hold at a time: a new close replaces it. UI thread; the app publishes Holds(slot) to the guest's input reads.
constexpr int kCloseHoldTicks = 120;
enum class CloseBy { kKeyboardOrMouse, kPad };
enum class PadRead { kOk, kBusy, kGone };  // GetRawPadState: RawPadStatus::kOk, kBusy, kNotConnected
class CloseHold {
 public:
  // At the close. `slot`: the pad whose press closed the menu (0-3; else nothing is held); `buttons`: its raw buttons
  // then (0: nothing held, the guest sees the pad live at once).
  void Start(CloseBy by, std::optional<int> slot, uint16_t buttons);
  // One pad poll of `slot`: a read of the held slot with no button down, a lost pad, or the bound ends the hold; a busy
  // read keeps it (and counts toward the bound). Other slots are ignored.
  void Step(int slot, PadRead read, uint16_t buttons);
  bool Holds(int slot) const { return on_ && slot == slot_; }
  void Clear() { on_ = false; }

 private:
  bool on_ = false;
  int slot_ = -1;
  int ticks_ = 0;
};

}  // namespace doa4::pad_menu
