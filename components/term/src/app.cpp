// === app.cpp =========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "app.h"

// component
#include "app_renderers.h"
#include "arg_form.h"
#include "clipboard.h"
#include "completer.h"
#include "input_pane.h"
#include "output_pane.h"
#include "parse_utils.h"
#include "signal_stack.h"
#include "signature_renderer.h"
#include "styles.h"
#include "text_wrap.h"
#include "unicode.h"
#include "util.h"

// sen
#include "sen/core/base/checked_conversions.h"

// ftxui
#include <ftxui/component/app.hpp>
#include <ftxui/component/component.hpp>
#include <ftxui/component/event.hpp>
#include <ftxui/component/loop.hpp>
#include <ftxui/dom/elements.hpp>
#include <ftxui/screen/box.hpp>
#include <ftxui/screen/string.hpp>
#include <ftxui/screen/terminal.hpp>

// std
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <deque>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace sen::components::term
{

namespace
{

/// Most visual lines of the input *text* to draw at once. Drawing all of a long line leaves the output
/// pane with no rows and clips the line the cursor is on.
constexpr int maxInputRows = 6;

/// Rows the input area can add beyond its text: a "N lines above" marker, a "N lines below" marker and
/// the exit-confirmation row. Anything that reserves space for the input has to count these, or it can
/// ask for rows the input has already taken and leave the output pane with none.
constexpr int maxInputExtraRows = 3;

/// Bracketed paste. The terminal wraps pasted text in these two markers once the application asks for
/// them, which is the only way to tell a paste from someone typing the same bytes. FTXUI neither asks
/// for them nor knows them, so term enables the mode and reads them out of the escape sequences FTXUI
/// could not match.
constexpr auto* enableBracketedPaste = "\x1b[?2004h";
constexpr auto* disableBracketedPaste = "\x1b[?2004l";
constexpr auto* pasteStart = "\x1b[200~";
constexpr auto* pasteEnd = "\x1b[201~";

/// How long a paste may go without input before term assumes its end marker was lost. FTXUI flushes an
/// incomplete escape sequence after 50 ms, so a paste that stalls inside the six bytes of the end
/// marker delivers it in pieces and none of them matches. Without a bound term stays in paste mode,
/// where it swallows every key.
constexpr unsigned pasteIdleLimitTicks = 60;  // 60 ticks @ 30 Hz = 2 s

}  // namespace

using sen::std_util::checkedConversion;

//--------------------------------------------------------------------------------------------------------------
// Helpers
//--------------------------------------------------------------------------------------------------------------

namespace
{

constexpr std::size_t commandPaneMaxLines = 5000U;
constexpr int pageScrollLines = 10;
constexpr int mouseWheelScrollLines = 3;
constexpr int completionMinWidth = 40;
constexpr int completionMaxRows = 10;
constexpr int completionColPadding = 3;

}  // namespace

//--------------------------------------------------------------------------------------------------------------
// UiState
//--------------------------------------------------------------------------------------------------------------

// App's own state, and App is the only thing that touches it: there is no invariant here for a
// private section to defend, and sixteen accessors would say less than this comment.
// NOLINTBEGIN(misc-non-private-member-variables-in-classes)
struct App::UiState
{
  OutputPane commandPane;
  InputPane inputPane;

  // When set, the input area is replaced by the form. Consumed by the render pass and the event
  // handler; cleared on submit or cancel.
  std::optional<ArgForm> activeForm;

  // Completion state
  std::vector<Completion> completionCandidates;
  int completionCycleIndex = -1;   // -1 = not cycling, 0+ = current candidate
  int completionReplaceFrom = 0;   // start of the token being replaced
  int completionReplaceTo = 0;     // end of it, so cycling leaves the rest of the line alone
  std::string completionOriginal;  // the original token before cycling started
  // The buffer the offsets above were measured against, so an edit or a cursor move made by
  // anything other than completion can be noticed.
  std::size_t completionBufferSize = 0;
  int completionCursorPos = 0;
  // Completion accept hint (description + action). The action is always shown; description is
  // truncated on narrow terminals.
  std::string completionHint;
  std::string completionHintAction;

  // Armed by the first ESC on an empty input; a confirmation row shows while it is set. The policy
  // is at the ESC handler in handleGlobalEvent.
  bool exitConfirmPending = false;

  // Set once the line is full, so the notice is printed once per episode rather than once per refused
  // character. A paste refused character by character would otherwise fill the output.
  bool inputFullReported = false;

  // Set when input was actually dropped, and cleared only when the user has edited the line since.
  // Submitting a line that was cut sends an argument the user never finished, and the failure is then
  // reported as a parse error naming text they did not type.
  bool inputTruncated = false;

  // Captured bounding box of the command pane from the previous frame. Used to know the exact height available for soft
  // clear.
  ftxui::Box lastCommandBox;

  /// Record the span a completion candidate replaces, and the state of the buffer it was measured
  /// against.
  void recordCompletionSpan(const std::string& buffer, int from, int to)
  {
    completionReplaceFrom = from;
    completionReplaceTo = to;
    completionBufferSize = buffer.size();
    completionCursorPos = cursorPos;
  }

  /// Write `text` over the recorded span, leaving the rest of the line alone, and leave the span around
  /// what was written so the next candidate swaps with it. Both ends are clamped: a recorded offset can
  /// outlive the text it was measured against, and std::string::replace throws if pos > size().
  void writeCompletion(std::string& buffer, const std::string& text)
  {
    const auto from = std::min(checkedConversion<std::size_t>(completionReplaceFrom), buffer.size());
    const auto to = std::clamp(checkedConversion<std::size_t>(completionReplaceTo), from, buffer.size());
    // Accepting a candidate on a full line would push past the bound, so `buffer.size() <= maxLineBytes`
    // would stop being an invariant. Cut on a codepoint boundary and measure the cursor from what was
    // actually written: the candidate's full length can leave the cursor past the end of the buffer, and
    // the next key in the same batch of events would index past it.
    const auto room = maxLineBytes - std::min(maxLineBytes, buffer.size() - (to - from));
    auto written = text.substr(0, std::min(text.size(), room));
    if (written.size() < text.size())
    {
      written = written.substr(0, prevCodepoint(text, written.size() + 1U));
      // Same hold as a cut keystroke: a candidate that did not fit is not what the user chose, and
      // submitting it sends a truncated object or method name.
      inputTruncated = true;
    }
    buffer.replace(from, to - from, written);
    cursorPos = checkedConversion<int>(from + written.size());
    recordCompletionSpan(buffer, checkedConversion<int>(from), cursorPos);
  }

  /// True while the recorded span still describes the buffer it was measured against. An edit or a
  /// cursor move from any other key invalidates it: cycling on a stale offset appends the candidate to a
  /// truncated token instead of replacing it.
  [[nodiscard]] bool completionSpanIsCurrent(const std::string& buffer) const
  {
    return buffer.size() == completionBufferSize && cursorPos == completionCursorPos;
  }

  void clearCompletion()
  {
    completionCandidates.clear();
    completionCycleIndex = -1;
    completionReplaceFrom = 0;
    completionReplaceTo = 0;
    completionOriginal.clear();
    completionHint.clear();
    completionHintAction.clear();
  }

  /// Cursor motion within the input line, stepping by codepoint or word rather than by byte so the
  /// cursor never lands inside a multi-byte UTF-8 sequence.
  bool handleInputMotion(const ftxui::Event& event)
  {
    const auto& buf = inputPane.getBuffer();
    const auto pos = checkedConversion<std::size_t>(cursorPos);
    auto setCursor = [this](std::size_t next) { cursorPos = checkedConversion<int>(next); };

    if (event == ftxui::Event::ArrowLeft)
    {
      setCursor(prevCodepoint(buf, pos));
      return true;
    }
    if (event == ftxui::Event::ArrowRight)
    {
      setCursor(nextCodepoint(buf, pos));
      return true;
    }
    if (event == ftxui::Event::ArrowLeftCtrl)
    {
      setCursor(prevWord(buf, pos));
      return true;
    }
    if (event == ftxui::Event::ArrowRightCtrl)
    {
      setCursor(nextWord(buf, pos));
      return true;
    }
    if (event == ftxui::Event::Home || event == ftxui::Event::CtrlA)
    {
      cursorPos = 0;
      return true;
    }
    if (event == ftxui::Event::End || event == ftxui::Event::CtrlE)
    {
      setCursor(buf.size());
      return true;
    }
    return false;
  }

  /// Character, word and line-kill erasures on the input buffer. Every erase steps by codepoint so a
  /// multi-byte character is never split into invalid UTF-8, and clears `inputTruncated` because erasing
  /// means the user has looked at the line.
  bool handleInputErase(const ftxui::Event& event)
  {
    auto& buf = inputPane.getBuffer();
    const auto pos = checkedConversion<std::size_t>(cursorPos);
    auto setCursor = [this](std::size_t next) { cursorPos = checkedConversion<int>(next); };

    if (event == ftxui::Event::Backspace)
    {
      auto from = prevCodepoint(buf, pos);
      buf.erase(from, pos - from);
      setCursor(from);
      inputTruncated = false;
      return true;
    }
    if (event == ftxui::Event::Delete)
    {
      auto to = nextCodepoint(buf, pos);
      buf.erase(pos, to - pos);
      inputTruncated = false;
      return true;
    }
    if (event == ftxui::Event::CtrlU)
    {
      buf.erase(0, pos);
      setCursor(0);
      inputTruncated = false;
      clearCompletion();
      return true;
    }
    if (event == ftxui::Event::CtrlK)
    {
      buf.erase(pos);
      inputTruncated = false;
      clearCompletion();
      return true;
    }
    // Ctrl+W only. Ctrl+Backspace cannot be told apart here: FTXUI's parser sends every byte below 32 as
    // a special and its uniformize table rewrites 0x08 to 0x7F, so Ctrl+Backspace arrives as
    // Event::Backspace and the Ctrl+H spelling is unreachable.
    if (event == ftxui::Event::CtrlW)
    {
      auto from = prevWord(buf, pos);
      buf.erase(from, pos - from);
      setCursor(from);
      inputTruncated = false;
      return true;
    }
    if (event == ftxui::Event::AltD)
    {
      auto to = nextWord(buf, pos);
      buf.erase(pos, to - pos);
      inputTruncated = false;
      return true;
    }
    return false;
  }

  int cursorPos = 0;

  UiState(InputPane::SubmitCallback onSubmit, const std::filesystem::path& historyFile): inputPane(std::move(onSubmit))
  {
    if (!historyFile.empty())
    {
      inputPane.setHistoryFile(historyFile);
      inputPane.loadHistory();
    }
  }
};
// NOLINTEND(misc-non-private-member-variables-in-classes)

//--------------------------------------------------------------------------------------------------------------
// App
//--------------------------------------------------------------------------------------------------------------

App::App(CommandHandler onCommand): onCommand_(std::move(onCommand)) {}

App::~App() { shutdown(); }

void App::setHistoryFile(std::filesystem::path path) { historyFile_ = std::move(path); }

void App::openArgForm(ArgForm form)
{
  ui_->activeForm = std::move(form);
  requestRedraw();
}

bool App::hasActiveForm() const noexcept { return ui_ && ui_->activeForm.has_value(); }

void App::appendOutput(std::string_view text)
{
  ui_->commandPane.appendText(text);
  requestRedraw();
}

void App::appendInfo(std::string_view text)
{
  ui_->commandPane.appendInfo(text);
  requestRedraw();
}

void App::appendElement(ftxui::Element element)
{
  ui_->commandPane.appendElement(std::move(element));
  requestRedraw();
}

std::size_t App::startPendingCall(std::string description)
{
  auto id = ++nextCallId_;
  ui_->commandPane.appendPendingCall(id, std::move(description));
  ++activePendingCount_;
  requestRedraw();
  return id;
}

void App::finishPendingCall(std::size_t id, ftxui::Element result)
{
  ui_->commandPane.replacePendingCall(id, std::move(result));
  if (activePendingCount_ > 0)
  {
    --activePendingCount_;
  }
  requestRedraw();
}

void App::appendLogOutput(std::string_view text)
{
  ui_->commandPane.appendText(text);
  requestRedraw();
}

void App::appendLogElement(ftxui::Element element)
{
  ui_->commandPane.appendElement(std::move(element));
  requestRedraw();
}

void App::appendEventElement(ftxui::Element element)
{
  ui_->commandPane.appendElement(std::move(element));
  requestRedraw();
}

void App::clearCommandPane()
{
  ui_->commandPane.clear();
  requestRedraw();
}

const std::deque<std::string>& App::getHistory() const { return ui_->inputPane.getHistory(); }

void App::setCompleter(Completer* completer) { completer_ = completer; }

void App::setPrompt(std::string_view prompt)
{
  ui_->inputPane.setPrompt(prompt);
  requestRedraw();
}

bool App::hasExited() const noexcept { return exited_; }
bool App::shutdownRequested() const noexcept { return shutdownRequested_; }
void App::requestShutdown() noexcept { shutdownRequested_ = true; }

//--------------------------------------------------------------------------------------------------------------
// Lifecycle
//--------------------------------------------------------------------------------------------------------------

void App::init()
{
  captureTerminalState();
  inputModesDisabled_ = false;

  screen_ = std::make_unique<ftxui::App>(ftxui::App::Fullscreen());

  ui_ = std::make_unique<UiState>(
    [this](const std::string& command)
    {
      if (onCommand_)
      {
        onCommand_(command);
      }
    },
    historyFile_);

  ui_->commandPane.setMaxLines(commandPaneMaxLines);

  auto input = createInputComponent();
  auto renderer = createRenderer(input);
  auto eventHandler = createEventHandler(renderer);
  loop_ = std::make_unique<ftxui::Loop>(screen_.get(), eventHandler);

  // FTXUI installed the fatal signal handlers when the Loop went up, without SA_ONSTACK, which drops
  // the alternate signal stack a stack-overflow report depends on. Its handlers are kept; only the flag
  // goes back.
  std::ignore = restoreAltStackOnFatalHandlers();

  // FTXUI's own reset writes to std::cout, which CoutRouter sends into the capture pipe from any
  // other thread, and misses SIGHUP, SIGQUIT and SIGBUS. Guard the real tty directly.
  installTerminalGuard();

  // Unverified on Windows. FTXUI 7.0.3 sets ENABLE_VIRTUAL_TERMINAL_INPUT, so the markers can arrive
  // and would reach the detector, but whether conhost or Windows Terminal emits them is unestablished
  // and the paste tests need a pty. If they never arrive, a multi-line paste runs one command per line,
  // as it did before bracketed paste. Settling it takes one Ctrl+V in a Windows Terminal.
  //
  // Asked after the Loop, which is where FTXUI installs the terminal: some terminals reset bracketed
  // paste when the alternate screen is entered, so asking earlier would leave the mode off.
  std::cout << enableBracketedPaste << std::flush;
}

//--------------------------------------------------------------------------------------------------------------
// Completion rendering
//--------------------------------------------------------------------------------------------------------------

ftxui::Element App::renderCompletionList() const
{
  auto total = ui_->completionCandidates.size();
  auto cycleIdx = ui_->completionCycleIndex;

  std::size_t maxTextWidth = 0;
  for (const auto& c: ui_->completionCandidates)
  {
    maxTextWidth = std::max(maxTextWidth, c.text.size());
  }
  int colWidth = checkedConversion<int>(maxTextWidth) + completionColPadding;

  auto termSize = ftxui::Terminal::Size();
  int availWidth = std::max(completionMinWidth, termSize.dimx - 2);
  int numCols = std::max(1, availWidth / colWidth);
  int numRows = checkedConversion<int>((total + checkedConversion<std::size_t>(numCols) - 1) /
                                       checkedConversion<std::size_t>(numCols));

  // Bounded by what the terminal can spare, not only by its own maximum: the input takes up to
  // maxInputRows, the rule one, and the output pane has to keep some rows or ftxui's hard shrink gives
  // it none and the user sees no output at all while a list is open.
  constexpr int minOutputRows = 3;
  const int spare = ftxui::Terminal::Size().dimy - maxInputRows - maxInputExtraRows - 1 - minOutputRows;
  // No floor: on a terminal too short to hold the input, the rule and three rows of output, the list
  // is not drawn at all rather than taking the row the promise reserved.
  const int rowBudget = std::min(completionMaxRows, spare);
  if (rowBudget < 1)
  {
    return ftxui::emptyElement();
  }

  int scrollOffset = 0;
  if (numRows > rowBudget && cycleIdx >= 0)
  {
    int selectedRow = cycleIdx % numRows;
    if (selectedRow >= rowBudget)
    {
      scrollOffset = selectedRow - rowBudget + 1;
    }
  }

  int visibleRows = std::min(numRows, rowBudget);

  ftxui::Elements rows;
  for (int row = scrollOffset; row < scrollOffset + visibleRows; ++row)
  {
    ftxui::Elements cells;
    for (int col = 0; col < numCols; ++col)
    {
      auto idx = checkedConversion<std::size_t>(col) * checkedConversion<std::size_t>(numRows) +
                 checkedConversion<std::size_t>(row);
      if (idx >= total)
      {
        break;
      }
      const auto& c = ui_->completionCandidates[idx];
      bool selected = (checkedConversion<int>(idx) == cycleIdx);
      auto lastDot = c.text.rfind('.');
      auto label = (lastDot != std::string::npos) ? c.text.substr(lastDot + 1) : c.text;
      auto entry = ftxui::text(label);
      if (selected)
      {
        entry = entry | ftxui::inverted;
      }
      else
      {
        entry = entry | styles::completionStyle(c.kind);
      }
      cells.push_back(ftxui::hbox({ftxui::text("  "), entry}) | ftxui::size(ftxui::WIDTH, ftxui::EQUAL, colWidth));
    }
    rows.push_back(ftxui::hbox(std::move(cells)));
  }

  {
    std::string info = "  ";
    if (cycleIdx >= 0)
    {
      info += std::to_string(cycleIdx + 1) + "/" + std::to_string(total);
      const auto& sel = ui_->completionCandidates[checkedConversion<std::size_t>(cycleIdx)];
      if (!sel.detail.empty())
      {
        info += "  " + sel.detail;
      }
      else if (!sel.display.empty())
      {
        info += "  " + sel.display;
      }
    }
    else if (numRows > completionMaxRows)
    {
      info += std::to_string(total) + " matches (Tab to cycle)";
    }
    rows.push_back(ftxui::text(info) | styles::mutedText() | styles::inputFg());
  }

  return ftxui::vbox(std::move(rows));
}

ftxui::Element App::renderCompletionHint() const
{
  // The action word (run/args) is rendered inline next to the cursor by the input
  // renderer, so this hint line only carries the description.
  const std::string& description = ui_->completionHint;
  const std::string leftPad = "  ";

  const auto termSize = ftxui::Terminal::Size();
  constexpr int rightMargin = 2;
  const int available = termSize.dimx - checkedConversion<int>(leftPad.size()) - rightMargin;

  // Cells against cells, and a cut on a codepoint boundary. Comparing `size()` in bytes against a cell
  // count truncates any description carrying a µ, a degree sign or an arrow early, and a byte cut can
  // land inside a codepoint whose remains ftxui then drops.
  std::string displayDescription = description;
  if (ftxui::string_width(displayDescription) > available)
  {
    if (available >= 4)
    {
      const auto room = static_cast<std::size_t>(available - 3);
      displayDescription = truncateUtf8(displayDescription, room);
      while (ftxui::string_width(displayDescription) > available - 3 && !displayDescription.empty())
      {
        displayDescription = truncateUtf8(displayDescription, displayDescription.size() - 1);
      }
      displayDescription += unicode::ellipsis;
    }
    else
    {
      displayDescription.clear();
    }
  }

  return ftxui::hbox({ftxui::text(leftPad), ftxui::text(displayDescription) | styles::mutedText()});
}

//--------------------------------------------------------------------------------------------------------------
// init() helpers
//--------------------------------------------------------------------------------------------------------------

/// The keys the input line itself handles: motion, erasing, history and text. Split out of
/// createInputComponent, which was one function holding a renderer and sixteen key branches.
bool App::handleInputKey(const ftxui::Event& event)
{
  auto& buf = ui_->inputPane.getBuffer();

  if (event == ftxui::Event::Return)
  {
    if (ui_->inputTruncated)
    {
      // The line is not what the user meant to send: submitting it reports a parse failure that
      // names text they never typed.
      ui_->commandPane.scrollToBottom();
      appendInfo("This line was cut at " + std::to_string(maxLineBytes) +
                 " bytes, so it is not what you sent. Escape clears it; edit it to send it anyway.");
      return true;
    }
    ui_->cursorPos = 0;
    ui_->commandPane.scrollToBottom();
    ui_->inputPane.submit();
    return true;
  }
  if (event == ftxui::Event::ArrowUp)
  {
    ui_->inputPane.historyUp();
    ui_->cursorPos = checkedConversion<int>(buf.size());
    // The line is a recalled one now, not the truncated one the hold was about.
    ui_->inputTruncated = false;
    return true;
  }
  if (event == ftxui::Event::ArrowDown)
  {
    ui_->inputPane.historyDown();
    ui_->cursorPos = checkedConversion<int>(buf.size());
    return true;
  }

  if (ui_->handleInputMotion(event) || ui_->handleInputErase(event))
  {
    return true;
  }

  // Recall by substring, so an earlier command can be found without pressing Up until it appears. The
  // query is whatever is already on the line, which needs no search prompt, and the typed line comes
  // back on ArrowDown.
  if (event == ftxui::Event::CtrlR)
  {
    if (!ui_->inputPane.searchHistory(buf))
    {
      appendInfo("No earlier command contains '" + buf + "'.");
      return true;
    }
    // buf is a reference into the pane's own buffer, which searchHistory has just replaced.
    ui_->cursorPos = checkedConversion<int>(buf.size());
    ui_->inputTruncated = false;
    ui_->clearCompletion();
    return true;
  }

  if (event.is_character())
  {
    // Pasted text arrives here one character at a time, so this is the only place it can be bounded.
    // Without a bound, a line long enough to fill the screen leaves the term alive but unable to act on
    // a key: it re-wraps the whole buffer every frame and the layout gives the output pane no rows.
    if (buf.size() + event.character().size() > maxLineBytes)
    {
      if (!ui_->inputFullReported)
      {
        appendInfo("The command line is full at " + std::to_string(maxLineBytes) +
                   " bytes, and the rest was dropped. Escape clears the line.");
        ui_->inputFullReported = true;
      }
      ui_->inputTruncated = true;
      return true;
    }
    buf.insert(checkedConversion<std::size_t>(ui_->cursorPos), event.character());
    ui_->cursorPos += checkedConversion<int>(event.character().size());
    ui_->inputFullReported = false;

    // The hold goes too. Refuse a two-byte character at 8,191 bytes and then type a one-byte one: the
    // insert succeeds, and without this the line still says it was cut and to "edit it to send it
    // anyway", which is the one thing the user has just done.
    ui_->inputTruncated = false;
    return true;
  }
  return false;
}

ftxui::Component App::createInputComponent()
{
  return ftxui::CatchEvent(
    ftxui::Renderer(
      [this](bool focused) -> ftxui::Element
      {
        auto& buf = ui_->inputPane.getBuffer();
        const auto& promptStr = ui_->inputPane.getPrompt();
        auto promptPathDeco = styles::promptPath();
        auto promptSymbolDeco = styles::promptSymbol();

        ui_->cursorPos = std::min(ui_->cursorPos, checkedConversion<int>(buf.size()));

        // Available width for soft-wrapping: first line subtracts the prompt width.
        auto termSize = ftxui::Terminal::Size();
        int termWidth = std::max(20, termSize.dimx);
        int promptWidth = ftxui::string_width(promptStr);
        int firstLineChars = std::max(1, termWidth - promptWidth);
        int contLineChars = std::max(1, termWidth);

        auto vlines = wrapToWidth(buf, firstLineChars, contLineChars);

        // Find which visual line contains the cursor.
        int cursorLine = 0;
        int cursorCol = ui_->cursorPos;  // column within the visual line's buffer segment
        for (int i = 0; i < checkedConversion<int>(vlines.size()); ++i)
        {
          const auto& vl = vlines[checkedConversion<std::size_t>(i)];
          // The cursor sits on this line if it falls within [bufStart, bufEnd).
          // Special case: cursor == bufEnd is on this line only if it's the last line
          // (the blinking cursor after the last character).
          if (ui_->cursorPos >= vl.bufStart &&
              (ui_->cursorPos < vl.bufEnd || i == checkedConversion<int>(vlines.size()) - 1))
          {
            cursorLine = i;
            cursorCol = ui_->cursorPos - vl.bufStart;
            break;
          }
        }

        // Draw a bounded number of visual lines: the prompt's and the cursor's are always among
        // them. Drawing all of a long line collapses the output pane to nothing.
        const auto visible = visibleLines(checkedConversion<int>(vlines.size()), cursorLine, maxInputRows);
        // The two gaps are counted apart: one number for everything, printed at the first gap, told the
        // reader the rest of the command was above the cursor when most of it was below.
        const int hiddenAbove = (visible.indices.size() > 1U) ? visible.indices[1] - 1 : 0;
        const int hiddenBelow =
          visible.indices.empty() ? 0 : checkedConversion<int>(vlines.size()) - 1 - visible.indices.back();

        ftxui::Elements rows;
        for (std::size_t shown = 0; shown < visible.indices.size(); ++shown)
        {
          const int i = visible.indices[shown];
          const auto& vl = vlines[checkedConversion<std::size_t>(i)];
          auto segment = buf.substr(checkedConversion<std::size_t>(vl.bufStart),
                                    checkedConversion<std::size_t>(vl.bufEnd - vl.bufStart));

          ftxui::Elements parts;
          if (vl.isFirst)
          {
            auto symPos = promptStr.find(unicode::promptSymbol);
            auto pathEnd = symPos != std::string::npos ? symPos : promptStr.size();
            std::string pathPart(promptStr.substr(0, pathEnd));

            parts.push_back(ftxui::text(pathPart) | promptPathDeco);

            if (symPos != std::string::npos)
            {
              // Length from the symbol, not a literal: a one-byte glyph would style two characters
              // after it, and a four-byte one would be cut in half and disappear.
              const auto symbolBytes = std::string_view(unicode::promptSymbol).size();
              parts.push_back(ftxui::text(std::string(promptStr.substr(symPos, symbolBytes))) | promptSymbolDeco);
              parts.push_back(ftxui::text(std::string(promptStr.substr(symPos + symbolBytes))));
            }
          }

          if (focused && i == cursorLine)
          {
            // The split is on a grapheme, not a codepoint: ftxui attaches a combining mark to the
            // character before it and drops one that begins an element, so a caret on a base character
            // would eat the accent after it and a caret on the mark itself would draw nothing.
            const auto cursorByte = checkedConversion<std::size_t>(cursorCol);
            const auto afterCursor = nextGrapheme(segment, cursorByte);
            auto before = segment.substr(0, cursorByte);
            auto atCursor =
              (cursorByte < segment.size()) ? segment.substr(cursorByte, afterCursor - cursorByte) : std::string(" ");
            auto after = (cursorByte < segment.size()) ? segment.substr(afterCursor) : std::string();
            parts.push_back(ftxui::text(before));
            parts.push_back(ftxui::text(atCursor) | ftxui::inverted | ftxui::focus);
            parts.push_back(ftxui::text(after));
          }
          else
          {
            parts.push_back(ftxui::text(segment));
          }

          // The accept hint, after the cursor on the last visual line and only when it fits. Errors
          // deliberately do not appear here: they rarely fit after the query and get their own row
          // below the input.
          bool isLastLine = (i == checkedConversion<int>(vlines.size()) - 1);
          if (isLastLine && focused && !ui_->completionHintAction.empty())
          {
            int promptCells = vl.isFirst ? promptWidth : 0;
            int segCells = ftxui::string_width(segment);
            // The cursor sits past the last character only when its byte offset reaches the segment's
            // length in bytes. Against the segment's width in cells this reads true mid-line on
            // anything non-ASCII and adds a cell the row does not use.
            int cursorExtraCell = (cursorLine == i && cursorCol >= checkedConversion<int>(segment.size())) ? 1 : 0;
            int usedCells = promptCells + segCells + cursorExtraCell;

            // "  " + ⏎ (1 cell) + action word (ASCII).
            constexpr int ghostPrefixCells = 3;
            int ghostCells = ghostPrefixCells + checkedConversion<int>(ui_->completionHintAction.size());

            if (usedCells + ghostCells < termWidth)
            {
              // Two leading spaces, then the return-symbol glyph (3 bytes, 1 cell), then
              // the action word (ASCII).
              std::string ghost = std::string("  ") + unicode::returnSymbol + ui_->completionHintAction;
              parts.push_back(ftxui::text(ghost) | styles::mutedText());
            }
          }

          rows.push_back(ftxui::hbox(std::move(parts)));

          // Say what is not on screen, at each point where something was left out.
          const bool lastShown = (shown + 1U == visible.indices.size());
          const int hidden = (shown == 0U) ? hiddenAbove : (lastShown ? hiddenBelow : 0);
          if (hidden > 0)
          {
            const std::string where = (shown == 0U) ? " lines above" : " lines below";
            rows.push_back(
              ftxui::hbox({ftxui::text("  "),
                           ftxui::text(std::string(unicode::ellipsis) + " " + std::to_string(hidden) + where) |
                             styles::mutedText()}));
          }
        }

        // Quit confirmation row: one ESC on an empty buffer arms this; a second ESC
        // shuts down; any other key cancels.
        if (ui_->exitConfirmPending)
        {
          rows.push_back(
            ftxui::hbox({ftxui::text("  "),
                         ftxui::text("Press ESC again to exit · any other key to cancel") | styles::mutedText()}));
        }

        return ftxui::vbox(std::move(rows));
      }),
    [this](const ftxui::Event& event) -> bool { return handleInputKey(event); });
}

ftxui::Component App::createRenderer(ftxui::Component wrappedInput)
{
  return ftxui::Renderer(
    wrappedInput,
    [this, wrappedInput]() -> ftxui::Element
    {
      int availableHeight = ui_->lastCommandBox.y_max - ui_->lastCommandBox.y_min + 1;
      if (availableHeight > 1 && ui_->commandPane.getVisibleHeight() != availableHeight)
      {
        ui_->commandPane.setVisibleHeight(availableHeight);
      }

      auto commandArea =
        ui_->commandPane.render() | ftxui::reflect(ui_->lastCommandBox) | styles::inputBg() | styles::inputFg();
      if (toastVisible())
      {
        commandArea = ftxui::dbox(
          {std::move(commandArea), ftxui::vbox({ftxui::filler(), ftxui::hbox({ftxui::filler(), renderToast()})})});
      }
      auto inputArea = wrappedInput->Render() | styles::inputBg() | styles::inputFg();

      ftxui::Element completionArea = ftxui::emptyElement();
      if (!ui_->completionCandidates.empty())
      {
        completionArea = renderCompletionList();
      }
      else if (!ui_->completionHint.empty() || !ui_->completionHintAction.empty())
      {
        completionArea = renderCompletionHint();
      }

      // A rule between the scrolling output and the input, so the prompt does not read as another output
      // line. It needs a background as well as a foreground: with only a foreground it sits on the
      // terminal's own background and reads as a stripe across a light theme.
      auto rule = ftxui::separator() | styles::mutedText() | styles::inputBg();

      if (ui_->activeForm.has_value())
      {
        // The input is not drawn while a form is open, so the form competes only with the output
        // pane, which keeps a few rows or ftxui's hard shrink leaves it none.
        constexpr int minOutputRows = 3;
        constexpr int formChromeRows = 3;
        const int fieldLines = ftxui::Terminal::Size().dimy - 1 - minOutputRows - formChromeRows;
        auto formArea = renderArgForm(*ui_->activeForm, fieldLines);
        return ftxui::vbox({commandArea | ftxui::flex, rule, std::move(formArea)}) | ftxui::flex;
      }

      ftxui::Elements rows;
      rows.push_back(commandArea | ftxui::flex);
      rows.push_back(rule);
      rows.push_back(completionArea | styles::completionBg() | styles::inputFg());
      rows.push_back(inputArea);
      return ftxui::vbox(std::move(rows)) | ftxui::flex;
    });
}

ftxui::Component App::createEventHandler(ftxui::Component renderer)
{
  return ftxui::CatchEvent(renderer,
                           [this](ftxui::Event event) -> bool
                           {
                             // Before everything else: inside a paste, keys are text.
                             if (handlePasteEvent(event))
                             {
                               return true;
                             }
                             if (ui_->activeForm.has_value())
                             {
                               if (handleFormEvent(event))
                               {
                                 return true;
                               }

                               // Scrolling, copy and help still work with a form open, so the signature
                               // being filled in can be read back. The set is deliberately narrow rather
                               // than all of handleGlobalEvent: Ctrl+D here would end the process with a
                               // half-filled form on screen.
                               if (event == ftxui::Event::PageUp || event == ftxui::Event::PageDown ||
                                   event == ftxui::Event::F1 || event == ftxui::Event::CtrlY ||
                                   event == ftxui::Event::CtrlL)
                               {
                                 return handleGlobalEvent(event);
                               }
                               return handleMouseEvent(event);
                             }
                             if (handleCompletionEvent(event))
                             {
                               return true;
                             }
                             if (handleGlobalEvent(event))
                             {
                               return true;
                             }
                             return handleMouseEvent(event);
                           });
}

//--------------------------------------------------------------------------------------------------------------
// Event sub-handlers
//--------------------------------------------------------------------------------------------------------------

bool App::handleFormEvent(ftxui::Event event)
{
  auto& form = *ui_->activeForm;

  if (event == ftxui::Event::Escape)
  {
    ui_->activeForm.reset();
    return true;
  }
  // Clear the focused field. Without a key for it, emptying a field means holding Backspace.
  if (event == ftxui::Event::CtrlU)
  {
    form.clearField();
    return true;
  }
  if (event == ftxui::Event::Tab || event == ftxui::Event::ArrowDown)
  {
    form.focusNext();
    return true;
  }
  if (event == ftxui::Event::TabReverse || event == ftxui::Event::ArrowUp)
  {
    form.focusPrev();
    return true;
  }
  if (event == ftxui::Event::Backspace)
  {
    form.backspace();
    return true;
  }
  if (event == ftxui::Event::CtrlN)
  {
    form.addElementToFocusedSequence();
    return true;
  }
  if (event == ftxui::Event::CtrlX)
  {
    form.removeFocusedSequenceElement();
    return true;
  }
  if (event == ftxui::Event::CtrlO)
  {
    form.toggleFocusedOptional();
    return true;
  }
  if (event == ftxui::Event::ArrowLeft)
  {
    form.cycleFocused(false);
    return true;
  }
  if (event == ftxui::Event::ArrowRight)
  {
    form.cycleFocused(true);
    return true;
  }
  if (event == ftxui::Event::Character(" "))
  {
    if (form.focusedEditor() == EditorKind::boolean)
    {
      form.toggleFocused();
      return true;
    }
    // An optional's row holds no text, so space cannot be meant as input there. Ctrl+O still works
    // and is the discard character on BSD terminals, where the line discipline can eat it.
    if (form.focusedIsOptionalRow())
    {
      form.toggleFocusedOptional();
      return true;
    }
  }
  if (event == ftxui::Event::Return)
  {
    auto result = form.trySubmit();
    if (result.isOk())
    {
      auto inlineCommand =
        formatInlineInvocation(form.objectName(), form.methodName(), form.method().getArgs(), result.getValue());
      ui_->activeForm.reset();
      if (onCommand_)
      {
        onCommand_(inlineCommand);
      }
      // The form dispatches straight to the command handler, so without this the call it built is
      // the one call the user cannot recall from history.
      ui_->inputPane.addToHistory(inlineCommand);
    }
    else
    {
      const auto& failure = result.getError();
      if (failure.fieldIndex < form.leafCount())
      {
        // Bounded: focusNext cycles, so an index that is not a leaf would spin here for ever. This runs
        // on the component thread, so that would hang the kernel and every component loaded in it.
        for (std::size_t step = 0; step < form.leafCount() && form.focusedIndex() != failure.fieldIndex; ++step)
        {
          form.focusNext();
        }
      }
      else
      {
        // No field is at fault, so there is nothing to focus and the form would otherwise just
        // refuse in silence.
        appendElement(renderError("Cannot Submit", failure.message));
      }
    }
    return true;
  }
  if (event.is_character())
  {
    form.insertText(event.character());
    return true;
  }

  // Swallow the editing keys the form does not use. Falling through sends them to the input component,
  // which is not on screen while the form is, so they would edit a buffer nobody can see and skip the
  // cursor clamp that lives in the renderer.
  //
  // Anything else returns false, and the caller then offers it to the scroll, copy and help handlers.
  return event == ftxui::Event::Delete || event == ftxui::Event::Backspace || event == ftxui::Event::Home ||
         event == ftxui::Event::CtrlA || event == ftxui::Event::End || event == ftxui::Event::CtrlE ||
         event == ftxui::Event::CtrlK || event == ftxui::Event::CtrlW || event == ftxui::Event::AltD ||
         event == ftxui::Event::ArrowLeftCtrl || event == ftxui::Event::ArrowRightCtrl;
}

void App::insertPastedText(std::string_view text)
{
  auto& buf = ui_->inputPane.getBuffer();
  if (buf.size() + text.size() > maxLineBytes)
  {
    if (!ui_->inputFullReported)
    {
      appendInfo("The command line is full at " + std::to_string(maxLineBytes) +
                 " bytes, and the rest of the paste was dropped. Escape clears the line.");
      ui_->inputFullReported = true;
    }
    ui_->inputTruncated = true;
    return;
  }

  buf.insert(checkedConversion<std::size_t>(ui_->cursorPos), text);
  ui_->cursorPos += checkedConversion<int>(text.size());
  ui_->inputFullReported = false;
  requestRedraw();
}

bool App::handlePasteEvent(ftxui::Event event)
{
  // A marker can arrive in pieces. FTXUI flushes an incomplete escape sequence after 50 ms and both
  // markers are six bytes, so a gap inside one emits a prefix like "\x1b[201" as one event and the "~"
  // as an ordinary character. Recognise a torn prefix of either marker, act on it as if it had arrived
  // whole, and swallow the tail that follows.
  // The tail of a marker already acted on, byte by byte. The split can fall anywhere, so this counts the
  // bytes still owed rather than looking for a "~".
  if (markerTailRemaining_ > 0)
  {
    if (event.is_character())
    {
      const auto consumed = std::min(markerTailRemaining_, event.character().size());
      markerTailRemaining_ -= consumed;
      return true;
    }
    // A redraw tick or a mouse report says nothing about the marker, and term posts Custom thirty times a
    // second: counting those as "the rest is never coming" would clear the counter within milliseconds of
    // setting it. Anything else does mean give up.
    if (event != ftxui::Event::Custom && !event.is_mouse() && !event.is_cursor_position())
    {
      markerTailRemaining_ = 0;
    }
  }

  // A proper prefix of a marker: act on the marker now and remember how much of it is still to arrive.
  // Three bytes ("\x1b[2") is the shortest prefix no ordinary key produces. The two markers differ only
  // in their fifth byte, so anything shorter is ambiguous, and the paste state decides it: inside a
  // paste the next marker is the end, outside it the start.
  {
    const std::string_view whole {pasting_ ? pasteEnd : pasteStart};
    const std::string& seen = event.input();
    if (seen.size() >= 3U && seen.size() < whole.size() && whole.compare(0, seen.size(), seen) == 0)
    {
      markerTailRemaining_ = whole.size() - seen.size();
      event = ftxui::Event::Special(std::string(whole));
    }
  }

  if (event == ftxui::Event::Special(pasteStart))
  {
    pasting_ = true;
    pastedLinesRun_ = 0;
    pasteIdleTicks_ = 0;
    // The recorded completion span indexes the buffer the paste is about to change.
    ui_->clearCompletion();
    // Otherwise a paste that inserts nothing leaves the confirmation armed, and the next Escape, which
    // the user means as "clear this", shuts the term down.
    ui_->exitConfirmPending = false;
    return true;
  }

  if (event == ftxui::Event::Special(pasteEnd))
  {
    pasting_ = false;
    if (pastedLinesRun_ > 0)
    {
      // Say how many ran, so a paste that was meant as one wrapped command is visible as the
      // several commands it became rather than only as the errors they produced.
      appendInfo("Pasted text ran " + std::to_string(pastedLinesRun_) + (pastedLinesRun_ == 1 ? " line." : " lines.") +
                 " Anything after the last line break is on the line, unsent.");
    }
    pastedLinesRun_ = 0;
    return true;
  }

  if (!pasting_)
  {
    return false;
  }

  // term posts Custom itself, to force a redraw. It is not pasted input, and treating it as such kept
  // the idle counter at zero thirty times a second, so the release below could never fire.
  if (event == ftxui::Event::Custom || event.is_mouse())
  {
    return false;
  }

  pasteIdleTicks_ = 0;

  // Escape ends a paste. Without it no key leaves paste mode, because everything below swallows what it
  // does not recognise, and a lost end marker would leave killing the process as the only way out.
  if (event == ftxui::Event::Escape)
  {
    pasting_ = false;
    pastedLinesRun_ = 0;
    appendInfo("Paste cancelled. The text received so far is on the line.");
    return true;
  }

  // A form takes pasted text as text too, without its editing keys firing.
  const bool intoForm = ui_->activeForm.has_value();

  // A line break inside pasted text runs the line, the way a shell does, which is what the text was
  // written for: a block of commands pasted to set a session up. Joining them with a space instead
  // made one wrapped command paste well and a block of commands paste into a single invalid line.
  // A command the sender's editor wrapped now arrives as its fragments.
  if (event == ftxui::Event::Return && !intoForm)
  {
    // A line the paste filled past maxLineBytes is not what was sent, and running it would report a
    // parse failure naming text nobody wrote. The "line is full" notice has already been shown.
    if (!ui_->inputPane.getBuffer().empty() && !ui_->inputTruncated)
    {
      ui_->cursorPos = 0;
      ui_->commandPane.scrollToBottom();
      ui_->inputPane.submit();
      ++pastedLinesRun_;
    }
    return true;
  }

  if (event == ftxui::Event::Return || event == ftxui::Event::Tab || event == ftxui::Event::TabReverse)
  {
    // A tab is a separator rather than the key of the same name, and a form takes a line break as
    // one too: its fields are single-line, so there is nothing for a break to submit.
    if (intoForm)
    {
      static_cast<void>(ui_->activeForm->insertText(" "));
    }
    else
    {
      insertPastedText(" ");
    }
    return true;
  }

  if (event.is_character())
  {
    if (intoForm)
    {
      if (!ui_->activeForm->insertText(event.character()) && !ui_->inputFullReported)
      {
        appendInfo("This field is full at " + std::to_string(maxLineBytes) +
                   " bytes, and the rest of the paste was dropped.");
        ui_->inputFullReported = true;
      }
    }
    else
    {
      insertPastedText(event.character());
    }
    return true;
  }

  // Everything else in a paste is dropped rather than acted on: an escape, a control byte, or a cursor
  // key the sender never meant to send.
  return true;
}

bool App::handleCompletionEvent(ftxui::Event event)
{
  auto& buf = ui_->inputPane.getBuffer();

  // The recorded span indexes the buffer, so a change from any other key makes it meaningless.
  if (!ui_->completionCandidates.empty() && !ui_->completionSpanIsCurrent(buf))
  {
    ui_->clearCompletion();
  }

  const bool cycling = ui_->completionCycleIndex >= 0;
  const bool continuesAPath =
    cycling && event == ftxui::Event::Character(".") &&
    (ui_->completionCandidates[checkedConversion<std::size_t>(ui_->completionCycleIndex)].kind ==
       CompletionKind::path ||
     ui_->completionCandidates[checkedConversion<std::size_t>(ui_->completionCycleIndex)].kind ==
       CompletionKind::object);

  if (cycling && (event == ftxui::Event::Return || continuesAPath))
  {
    const auto& sel = ui_->completionCandidates[checkedConversion<std::size_t>(ui_->completionCycleIndex)];

    if (continuesAPath)
    {
      ui_->writeCompletion(buf, sel.text + ".");
      ui_->clearCompletion();

      auto nextResult = completer_->complete(buf, ui_->cursorPos);
      if (!nextResult.candidates.empty())
      {
        ui_->recordCompletionSpan(buf, nextResult.replaceFrom, nextResult.replaceTo);
        ui_->completionOriginal =
          buf.substr(checkedConversion<std::size_t>(nextResult.replaceFrom),
                     checkedConversion<std::size_t>(nextResult.replaceTo - nextResult.replaceFrom));
        ui_->completionCandidates = std::move(nextResult.candidates);
        ui_->completionCycleIndex = -1;
      }
    }
    else
    {
      std::string description = !sel.detail.empty() ? sel.detail : sel.display;
      std::string action;
      if (sel.kind == CompletionKind::method)
      {
        action = (sel.argCount == 0U) ? "run" : "args";
      }
      ui_->writeCompletion(buf, sel.text + " ");
      ui_->clearCompletion();
      ui_->completionHint = std::move(description);
      ui_->completionHintAction = std::move(action);
    }
    return true;
  }

  // Every key that edits the line or moves within it ends the completion, including the accept hint
  // left over from the last one. Cursor motion and word erase were missing, so the hint stayed on
  // screen describing a token the cursor had left.
  const bool editsOrMoves = event.is_character() || event == ftxui::Event::Return || event == ftxui::Event::Backspace ||
                            event == ftxui::Event::Delete || event == ftxui::Event::ArrowUp ||
                            event == ftxui::Event::ArrowDown || event == ftxui::Event::ArrowLeft ||
                            event == ftxui::Event::ArrowRight || event == ftxui::Event::ArrowLeftCtrl ||
                            event == ftxui::Event::ArrowRightCtrl || event == ftxui::Event::Home ||
                            event == ftxui::Event::End || event == ftxui::Event::CtrlW;
  if (editsOrMoves &&
      (!ui_->completionCandidates.empty() || !ui_->completionHint.empty() || !ui_->completionHintAction.empty()))
  {
    ui_->clearCompletion();
  }

  if (event == ftxui::Event::Escape && !ui_->completionCandidates.empty())
  {
    if (ui_->completionCycleIndex >= 0)
    {
      ui_->writeCompletion(buf, ui_->completionOriginal);
    }
    ui_->clearCompletion();
    return true;
  }

  if (event == ftxui::Event::Tab && completer_ != nullptr)
  {
    if (!ui_->completionCandidates.empty())
    {
      ui_->completionCycleIndex =
        (ui_->completionCycleIndex + 1) % checkedConversion<int>(ui_->completionCandidates.size());
      ui_->writeCompletion(buf,
                           ui_->completionCandidates[checkedConversion<std::size_t>(ui_->completionCycleIndex)].text);
      return true;
    }

    auto result = completer_->complete(buf, ui_->cursorPos);
    while (result.candidates.size() == 1)
    {
      auto& c = result.candidates[0];
      bool needsContinuation = (c.kind == CompletionKind::path || c.kind == CompletionKind::object);

      // Through writeCompletion, not a raw replace: it is the only writer that clamps the recorded span
      // against the buffer and holds the line to maxLineBytes.
      if (needsContinuation)
      {
        ui_->recordCompletionSpan(buf, result.replaceFrom, result.replaceTo);
        ui_->writeCompletion(buf, c.text + ".");
        result = completer_->complete(buf, ui_->cursorPos);
      }
      else
      {
        ui_->recordCompletionSpan(buf, result.replaceFrom, result.replaceTo);
        ui_->writeCompletion(buf, c.text + " ");
        std::string description = !c.detail.empty() ? c.detail : c.display;
        std::string action;
        if (c.kind == CompletionKind::method)
        {
          action = (c.argCount == 0U) ? "run" : "args";
        }
        ui_->completionHint = std::move(description);
        ui_->completionHintAction = std::move(action);
        result.candidates.clear();
        break;
      }
    }

    if (result.candidates.size() > 1)
    {
      ui_->recordCompletionSpan(buf, result.replaceFrom, result.replaceTo);
      ui_->completionOriginal = buf.substr(checkedConversion<std::size_t>(result.replaceFrom),
                                           checkedConversion<std::size_t>(result.replaceTo - result.replaceFrom));

      auto common = Completer::commonPrefix(result.candidates);
      if (common.size() > ui_->completionOriginal.size())
      {
        ui_->writeCompletion(buf, common);
        ui_->completionOriginal = common;
      }

      ui_->completionCandidates = std::move(result.candidates);
      ui_->completionCycleIndex = -1;
    }
    return true;
  }

  if (event == ftxui::Event::TabReverse && !ui_->completionCandidates.empty())
  {
    auto n = checkedConversion<int>(ui_->completionCandidates.size());
    ui_->completionCycleIndex = (ui_->completionCycleIndex - 1 + n) % n;
    ui_->writeCompletion(buf,
                         ui_->completionCandidates[checkedConversion<std::size_t>(ui_->completionCycleIndex)].text);
    return true;
  }

  return false;
}

bool App::handleGlobalEvent(ftxui::Event event)
{
  // Ctrl+D exits, but only from an empty line, as every shell does. A Ctrl+D inside a paste never reaches
  // here, because handlePasteEvent runs first and drops it; a Ctrl+D typed on a line with text in it does,
  // and quitting on that would end the term with a half-typed line on screen.
  if (event == ftxui::Event::CtrlD)
  {
    if (!ui_->inputPane.getBuffer().empty())
    {
      appendInfo("Ctrl+D exits from an empty line. Clear it first, or use 'exit'.");
      return true;
    }
    appendInfo("Shutting down...");
    exited_ = true;
    shutdownRequested_ = true;
    return true;
  }

  // k9s-style ESC handling: cancel the current context, then require a second press to
  // quit from the top level. Form-active and completion-active ESCs are already consumed
  // higher up in the dispatch chain, so here ESC always talks to the input pane.
  if (event == ftxui::Event::Escape)
  {
    auto& buf = ui_->inputPane.getBuffer();
    if (!buf.empty())
    {
      // Non-empty buffer: discard input. Also clear any transient UI state that the
      // buffer drove (error-reveal, completion cycle) so the user sees a clean prompt.
      buf.clear();
      ui_->cursorPos = 0;
      ui_->exitConfirmPending = false;
      ui_->clearCompletion();
      // The refusal message tells the user to press Escape, so Escape has to release the hold.
      ui_->inputTruncated = false;
      requestRedraw();
      return true;
    }
    if (ui_->exitConfirmPending)
    {
      appendInfo("Shutting down...");
      exited_ = true;
      shutdownRequested_ = true;
      return true;
    }
    ui_->exitConfirmPending = true;
    requestRedraw();
    return true;
  }

  // Any other user-input key dismisses an armed quit confirmation. Fall through so the key still does
  // its normal job. Internal events must not count as dismissal: the safety-net redraw posted via
  // Event::Custom would clear the confirmation row almost as soon as it appeared.
  if (ui_->exitConfirmPending && event != ftxui::Event::Custom && !event.is_mouse() && !event.is_cursor_position() &&
      !event.is_cursor_shape())
  {
    ui_->exitConfirmPending = false;
    requestRedraw();
  }

  if (event == ftxui::Event::CtrlL)
  {
    ui_->commandPane.softClear();
    requestRedraw();
    return true;
  }

  if (event == ftxui::Event::F1)
  {
    if (onCommand_)
    {
      onCommand_("help");
    }
    return true;
  }

  if (event == ftxui::Event::CtrlY)
  {
    copySelectionToClipboard();
    return true;
  }

  // The scroll position is a fraction of the content, so the first press can land inside the rows
  // already on screen and move nothing.
  auto& activeOutput = ui_->commandPane;

  if (event == ftxui::Event::PageUp)
  {
    activeOutput.scrollUp(pageScrollLines);
    return true;
  }
  if (event == ftxui::Event::PageDown)
  {
    activeOutput.scrollDown(pageScrollLines);
    return true;
  }

  return false;
}

bool App::handleMouseEvent(ftxui::Event event)
{
  if (!event.is_mouse())
  {
    return false;
  }

  auto& mouse = event.mouse();

  // Defer the clipboard copy until after RunOnce(), so FTXUI has already folded the Released event into
  // its selection state.
  if (mouse.button == ftxui::Mouse::Left && mouse.motion == ftxui::Mouse::Released)
  {
    selectionCheckPending_ = true;
  }

  // The wheel handlers below return true on purpose. FTXUI's selection is anchored to a screen
  // rectangle rather than to content, so a selection kept across a scroll would stay put while the
  // text slid under it. Returning true makes App::HandleSelection drop it.

  if (mouse.button == ftxui::Mouse::WheelUp)
  {
    ui_->commandPane.scrollUp(mouseWheelScrollLines);
    return true;
  }
  if (mouse.button == ftxui::Mouse::WheelDown)
  {
    ui_->commandPane.scrollDown(mouseWheelScrollLines);
    return true;
  }
  return false;
}

/// How long a toast stays up. Long enough to read a short line without the eye having to hurry, short
/// enough that it is gone before it becomes part of the furniture.
constexpr auto toastDuration = std::chrono::milliseconds(1500);

void App::showToast(std::string text)
{
  toastText_ = std::move(text);
  toastUntil_ = std::chrono::steady_clock::now() + toastDuration;
  requestRedraw();
}

bool App::toastVisible() const { return !toastText_.empty() && std::chrono::steady_clock::now() < toastUntil_; }

ftxui::Element App::renderToast() const
{
  return ftxui::borderRounded(ftxui::text(" " + toastText_ + " ") | styles::inputFg()) | styles::completionBg();
}

void App::tick()
{
  if (loop_ && !loop_->HasQuitted())
  {
    // Only redraw when something changed (every mutation setter flips needsRedraw_), while a pending
    // call animates its spinner, or periodically as a safety net. FTXUI redraws for keyboard, mouse and
    // resize events by itself.
    // End a paste whose end marker never arrived, so the term cannot be left swallowing every key.
    if (pasting_ && ++pasteIdleTicks_ >= pasteIdleLimitTicks)
    {
      pasting_ = false;
      pasteIdleTicks_ = 0;
      pastedLinesRun_ = 0;
      appendInfo("The paste did not finish, so it was ended here. Check the line before pressing Enter.");
      requestRedraw();
    }

    // Re-asserted rather than set once. FTXUI's SIGTSTP handling uninstalls and reinstalls the terminal
    // around the stop, and its reinstall knows nothing about bracketed paste, so after Ctrl+Z and `fg`
    // the mode would be off. Eight bytes a second is cheaper than detecting the resume.
    constexpr unsigned pasteModeReassertTicks = 30;  // once a second at 30 Hz
    if (++pasteModeTicks_ >= pasteModeReassertTicks)
    {
      pasteModeTicks_ = 0;
      if (!inputModesDisabled_)
      {
        reassertTerminalGuard();
        std::cout << enableBracketedPaste << std::flush;
      }
    }

    // The clipboard helper runs on its own thread, so its failure arrives after the copy was reported.
    // Saying so here is the only honest report left.
    if (auto failure = clipboard::takeFailure(); failure.has_value())
    {
      appendInfo(*failure);
    }

    // Nothing drives a toast but the clock, so the frames it is up have to be requested, and one more
    // after it goes to rub it out.
    const bool toastUp = toastVisible();
    if (toastUp || toastWasVisible_)
    {
      requestRedraw();
    }
    toastWasVisible_ = toastUp;

    constexpr unsigned idleRedrawTicks = 15;  // 15 ticks @ 30 Hz = 500 ms
    const bool animating = activePendingCount_ > 0;
    const bool safetyNet = (idleTickCount_ >= idleRedrawTicks);
    if (needsRedraw_ || animating || safetyNet)
    {
      needsRedraw_ = false;
      idleTickCount_ = 0;
      screen_->PostEvent(ftxui::Event::Custom);
    }
    else
    {
      ++idleTickCount_;
    }
    loop_->RunOnce();

    if (selectionCheckPending_)
    {
      selectionCheckPending_ = false;
      auto sel = screen_->GetSelection();
      if (!sel.empty() && sel != lastCopiedSelection_)
      {
        copyToClipboardAndReport(std::move(sel));
      }
    }
  }
  else
  {
    exited_ = true;
    prepareShutdown();
  }
}

void App::prepareShutdown() noexcept
{
  if (!screen_ || inputModesDisabled_)
  {
    return;
  }

  inputModesDisabled_ = true;
  if (!disableTerminalInputModes())
  {
    std::cout << disableBracketedPaste << std::flush;
  }
  flushTerminalInput();
}

void App::shutdown()
{
  // Nothing to undo if the terminal was never installed. Destroying an App that never ran, as a unit
  // test does, would otherwise write a bracketed-paste escape onto the test runner's stdout.
  if (!screen_)
  {
    return;
  }

  prepareShutdown();
  loop_.reset();
  screen_.reset();
  uninstallTerminalGuard();
}

void App::copyToClipboardAndReport(std::string text)
{
  // Codepoints, not bytes: text.size() over-reports anything non-ASCII.
  const auto characters = codepointCount(text);
  clipboard::copy(text);
  lastCopiedSelection_ = std::move(text);
  showToast("Copied " + std::to_string(characters) + (characters == 1 ? " character" : " characters"));
}

void App::copySelectionToClipboard()
{
  if (!screen_)
  {
    return;
  }
  auto text = screen_->GetSelection();
  if (text.empty())
  {
    appendInfo("Nothing selected. Drag the mouse over text, then press Ctrl+Y.");
    return;
  }
  copyToClipboardAndReport(std::move(text));
}

}  // namespace sen::components::term
