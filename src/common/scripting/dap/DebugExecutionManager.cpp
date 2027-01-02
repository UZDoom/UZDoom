/*
** DebugExecutionManager.cpp
**
**
**
**---------------------------------------------------------------------------
**
** Copyright 2025 nikitalita
** Copyright 2025-2026 UZDoom Maintainers and Contributors
**
** SPDX-License-Identifier: GPL-3.0-or-later
**
**---------------------------------------------------------------------------
**
** Code written prior to 2026 is also licensed under:
**
** SPDX-License-Identifier: MIT
**
**---------------------------------------------------------------------------
**
*/

#include "DebugExecutionManager.h"
#include "vmintern.h"

#include <thread>
// #include "Window.h"
#include "GameInterfaces.h"
#if defined(_WIN32) && !defined(FEATURE_WIN32_SDL3)
extern void I_GetWindowEvent();
extern bool win32EnableInput;
#elif !defined(__APPLE__)
#include <SDL3/SDL_events.h>
#endif

namespace DebugServer
{
// using namespace RE::BSScript::Internal;
static constexpr const char *pauseReasonStrings[] = {"none", "step", "breakpoint", "paused", "exception"};
static constexpr size_t pauseReasonStringsSize = sizeof(pauseReasonStrings) / sizeof(pauseReasonStrings[0]);
static_assert(pauseReasonStringsSize == static_cast<int>(DebugExecutionManager::pauseReason::exception) + 1, "pauseReasonStrings size mismatch");
static constexpr const char *exceptionStrings[]
	= {"Other", "ReadNil", "WriteNil", "TooManyTries", "ArrayOutOfBounds", "DivisionByZero", "BadSelf", "StringFormat"};
static constexpr size_t exceptionStringsSize = sizeof(exceptionStrings) / sizeof(exceptionStrings[0]);
static_assert(exceptionStringsSize == X_FORMAT_ERROR + 1, "exceptionStrings size mismatch");

static constexpr const char *exceptionFilters[] = {"VM"};
static constexpr const char *exceptionFilterDescriptions[] = {"VM exceptions"};
static_assert(sizeof(exceptionFilters) / sizeof(exceptionFilters[0]) == (size_t)DebugExecutionManager::ExceptionFilter::kMAX, "exceptionFilters size mismatch");
static_assert(
	sizeof(exceptionFilterDescriptions) / sizeof(exceptionFilterDescriptions[0]) == (size_t)DebugExecutionManager::ExceptionFilter::kMAX,
	"exceptionFilterDescriptions size mismatch");

namespace {
const VMOP * getJumpTarget(const VMOP *pc, const VMScriptFunction *func)
{
	const VMOP *end = func->Code + func->CodeSize;
	if (!func || pc < func->Code || pc >= end){
		return nullptr;
	}
	if (pc->op == OP_JMP){
		return pc + 1 + pc->i24;
	} else if (pc->op < NUM_OPS) {
		auto mode = OpInfo[pc->op].Mode;
		if (pc + 1 < end && (OpInfo[pc->op].Mode & MODE_ATYPE) == MODE_ACMP && (pc + 1)->op == OP_JMP){
			return (pc + 1) + 1 + pc[1].i24;
		} else if (pc->op == OP_IJMP) {
			auto target = pc;
			target = pc + (pc->a);
			assert(target[1].op == OP_JMP);
			target += 1 + 1 + target[1].i24;
			return target;
		}
	}
	return nullptr;
}

bool instructionIs8bytes(const VMOP *pc, const VMScriptFunction *func)
{
	if (pc < func->Code || pc + 1 >= func->Code + func->CodeSize){
		return false;
	}
	VM_UBYTE opcode = pc->op;
	VM_UBYTE nextOpcode = (pc + 1)->op;
	if (nextOpcode == OP_RESULT && (opcode == OP_CALL || opcode == OP_CALL_K)) {
		return true;
	} else if (nextOpcode == OP_JMP && opcode < NUM_OPS && (OpInfo[opcode].Mode & MODE_ATYPE) == MODE_ACMP) {
		return true;
	}
	return false;
}
} // namespace

void DebugExecutionManager::_SetLastInstruction(const VMOP *pc, VMScriptFunction *func)
{
	if (m_granularity != kInstruction && func)
	{
		m_lastLine = func->PCToLine(pc);
	}
	else
	{
		m_lastLine = -1;
	}
	m_lastInstruction = pc;
}

DebugExecutionManager::pauseReason DebugExecutionManager::CheckState(VMFrameStack *stack, VMReturn *ret, int numret, const VMOP *pc)
{
	switch (m_state)
	{
	case DebuggerState::kPaused:
	{
		return pauseReason::paused;
	}
	case DebuggerState::kRunning:
	{
		if (m_breakpointManager->GetExecutionIsAtValidBreakpoint(stack, ret, numret, pc))
		{
			return pauseReason::breakpoint;
		}
	}
	break;
	case DebuggerState::kStepping:
	{
		std::lock_guard<std::mutex> lock(m_instructionMutex);
		if (m_breakpointManager->GetExecutionIsAtValidBreakpoint(stack, ret, numret, pc))
		{
			return pauseReason::breakpoint;
		}
		else if (!RuntimeState::GetStack(m_currentStepStackId))
		{
			return pauseReason::CONTINUING;
		}
		else if (m_currentStepStackFrame)
		{

			auto lastInst = m_lastInstruction;
			const int lastLine = m_lastLine;
			if (stack->HasFrames())
			{
				ptrdiff_t stepFrameIndex = RuntimeState::GetStackFrameIndex(stack, m_currentStepStackFrame);
				if (stepFrameIndex == -1)
				{
					m_currentStepStackFrame = nullptr;
				}
				else if (!(m_currentVMFunction && m_currentStepStackFrame->Func == m_currentVMFunction))
				{
					stepFrameIndex = -1;
				}

				// Only get the function if we're not stepping by instruction and the frame exists
				if (m_granularity != kInstruction && stepFrameIndex != -1)
				{
					// if we're in the same frame...
					if (stepFrameIndex == 0)
					{
						VMScriptFunction *func = !IsFunctionNative(m_currentStepStackFrame->Func) ? dynamic_cast<VMScriptFunction *>(m_currentStepStackFrame->Func) : nullptr;
						_SetLastInstruction(pc, func);
						// ...and the line is the same...
						if (func && lastLine == func->PCToLine(pc) && lastInst)
						{
							if (lastInst == pc - 1 || // last instruction was at the previous address
								(lastInst == pc - 2 && instructionIs8bytes(lastInst, func)) || // last instruction was at the previous address and the instruction is 8 bytes
								getJumpTarget(lastInst, func) == pc)
							{
								// NONE will cause the function to continue execution without resetting the step state
								return pauseReason::NONE;
							}
						}

					}
				}

				switch (m_currentStepType)
				{
				case StepType::STEP_IN:
					return pauseReason::step;
					break;
				case StepType::STEP_OUT:
					// If the stack exists, but the original frame is gone, we know we're in a previous frame now.
					if (stepFrameIndex == -1)
					{
						return pauseReason::step;
					}
					break;
				case StepType::STEP_OVER:
					if (stepFrameIndex <= 0)
					{
						return pauseReason::step;
					}
					break;
				}
			}
			// we deliberately don't set shouldContinue here in an else here, as we want to continue until we hit the next step point
		}
		else
		{
			// no more frames on stack, should continue
			if (!stack->HasFrames())
			{
				return pauseReason::CONTINUING;
			}
		}
	}
	break;
	}
	return pauseReason::NONE;
}

void DebugExecutionManager::ResetStepState(DebuggerState state, VMFrameStack *stack)
{
	std::lock_guard<std::mutex> lock(m_instructionMutex);
	// `stack` is thread_local, we're currently on that thread,
	// and the debugger will be running in a separate thread, so we need to set it here.

	m_currentStepStackId = 0;
	m_currentStepStackFrame = nullptr;
	m_currentVMFunction = nullptr;
	if (state == DebuggerState::kPaused && stack)
	{
		RuntimeState::m_GlobalVMStack = stack;
	}
	else if (state == DebuggerState::kRunning)
	{
		m_lastLine = -1;
		m_lastInstruction = nullptr;
	}
	m_state = state;
}

void DebugExecutionManager::WaitWhilePaused(pauseReason pauseReason, VMFrameStack *stack)
{
	if (pauseReason != pauseReason::NONE)
	{
		if (pauseReason > pauseReason::NONE)
		{
#if defined(_WIN32) && !defined(FEATURE_WIN32_SDL3)
			win32EnableInput = false;
#endif

			while (m_state == DebuggerState::kPaused)
			{
#if defined(_WIN32) && !defined(FEATURE_WIN32_SDL3)
				I_GetWindowEvent();
#elif !defined(__APPLE__)
				// prevents the window becoming "not responding" and flush input events that come up during pause down the drain
				SDL_PumpEvents();
				SDL_FlushEvents(SDL_EVENT_KEY_DOWN, SDL_EVENT_TEXT_EDITING_CANDIDATES);
				SDL_FlushEvents(SDL_EVENT_MOUSE_MOTION, SDL_EVENT_MOUSE_WHEEL);
#endif
				using namespace std::chrono_literals;
				std::this_thread::sleep_for(100ms);
			}
#if defined(_WIN32) && !defined(FEATURE_WIN32_SDL3)
			win32EnableInput = true;
#endif
		}
		std::lock_guard<std::mutex> lock(m_instructionMutex);
		// reset the state
		m_runtimeState->Reset();
		if (m_state != DebuggerState::kRunning && stack)
		{
			RuntimeState::m_GlobalVMStack = stack;
		}
	}
}

void DebugExecutionManager::HandleInstruction(VMFrameStack *stack, VMReturn *ret, int numret, const VMOP *pc)
{
	if (m_closed)
	{
		return;
	}


	pauseReason pauseReason = CheckState(stack, ret, numret, pc);
	switch (pauseReason)
	{
	case pauseReason::NONE:
		break;
	case pauseReason::CONTINUING:
	{
		ResetStepState(DebuggerState::kRunning, stack);
		if (m_session)
		{
			dap::ContinuedEvent event;
			event.allThreadsContinued = true;
			event.threadId = 1;
			m_session->send(event);
		}
	}
	break;
	default: // not NONE
	{
		// don't reset the last line or last instruction here
		ResetStepState(DebuggerState::kPaused, stack);
		if (m_session)
		{
			dap::StoppedEvent event;
			event.allThreadsStopped = true;
			event.reason = pauseReasonStrings[(int)pauseReason];
			if (pauseReason == pauseReason::breakpoint)
			{
				m_breakpointManager->SetBPStoppedEventInfo(stack, event);
			}
			event.threadId = 1;
			m_session->send(event);
		}
		// TODO: How to do this in GZDoom?
		// Window::ReleaseFocus();
	}
	break;
	}
	WaitWhilePaused(pauseReason, stack);
}

void DebugExecutionManager::HandleException(EVMAbortException reason, const std::string &message, const std::string &stackTrace)
{
	if (m_exceptionFilters.empty())
	{
		return;
	}
	// If we're in a VM exception being thrown, we're on the main thread
	ResetStepState(DebuggerState::kPaused, &GlobalVMStack);
	if (m_session)
	{
		auto event = dap::StoppedEvent();
		event.allThreadsStopped = true;
		if (!stackTrace.empty())
		{
			event.text = message + "\n" + stackTrace;
		}
		else
		{
			event.text = message;
		}
		event.reason = "exception";
		event.description = "Paused on exception: " + (((size_t)reason < exceptionStringsSize) ? std::string(exceptionStrings[(int)reason]) : "Unknown");
		event.threadId = 1;
		m_session->send(event);
	};
	WaitWhilePaused(pauseReason::exception, nullptr);
}


void DebugExecutionManager::Open(std::shared_ptr<dap::Session> ses)
{
	std::lock_guard<std::mutex> lock(m_instructionMutex);
	m_closed = false;
	m_session = ses;
}

void DebugExecutionManager::Close()
{
	std::lock_guard<std::mutex> lock(m_instructionMutex);
	m_state = DebuggerState::kRunning;
	m_closed = true;
	m_session = nullptr;
}

bool DebugExecutionManager::Continue()
{
	std::lock_guard<std::mutex> lock(m_instructionMutex);
	m_state = DebuggerState::kRunning;
	if (m_session){
		m_session->send(dap::ContinuedEvent());
	}
	return true;
}

bool DebugExecutionManager::Pause()
{
	if (m_state == DebuggerState::kPaused)
	{
		return false;
	}
	std::lock_guard<std::mutex> lock(m_instructionMutex);
	m_state = DebuggerState::kPaused;
	return true;
}

bool DebugExecutionManager::Step(uint32_t stackId, const StepType stepType, StepGranularity stepGranularity)
{
	if (m_state != DebuggerState::kPaused)
	{
		return false;
	}
	std::lock_guard<std::mutex> lock(m_instructionMutex);
	const auto stack = RuntimeState::GetStack(stackId);
	if (stack)
	{
		if (stack->HasFrames())
		{
			m_currentStepStackFrame = stack->TopFrame();
			if (m_currentStepStackFrame)
			{
				m_currentVMFunction = m_currentStepStackFrame->Func;
			}
		}
		else
		{
			m_currentStepStackFrame = nullptr;
		}
	}
	else
	{
		return false;
	}

	m_currentStepStackId = stackId;
	m_currentStepType = stepType;
	m_granularity = stepGranularity;
	if (m_granularity != kInstruction && m_currentStepStackFrame)
	{
		VMScriptFunction *func = !IsFunctionNative(m_currentStepStackFrame->Func) ? dynamic_cast<VMScriptFunction *>(m_currentStepStackFrame->Func) : nullptr;
		_SetLastInstruction(m_currentStepStackFrame->PC, func);
	}
	else
	{
		m_lastInstruction = nullptr;
		m_lastLine = -1;
	}
	m_state = DebuggerState::kStepping;

	return true;
}

dap::array<dap::Breakpoint> DebugExecutionManager::SetExceptionBreakpointFilters(const std::vector<std::string> &filterIds)
{
	m_exceptionFilters.clear();
	dap::array<dap::Breakpoint> breakpoints;
	for (unsigned int i = 0; i < filterIds.size(); i++)
	{
		auto breakpoint = dap::Breakpoint();
		int64_t id = (int64_t)DebugExecutionManager::GetFilterID(filterIds[i]);
		breakpoint.id = id;
		breakpoint.verified = false;
		if (id != -1)
		{
			m_exceptionFilters.insert((ExceptionFilter)id);
			breakpoint.verified = true;
		}
		else
		{
			breakpoint.reason = "failed";
			breakpoint.message = "No such exception filter";
		}
		breakpoints.push_back(breakpoint);
	}
	return breakpoints;
}

DebugExecutionManager::ExceptionFilter DebugExecutionManager::GetFilterID(const std::string &filter_string)
{
	for (int i = 0; i < (int)ExceptionFilter::kMAX; i++)
	{
		if (filter_string == exceptionFilters[i])
		{
			return (ExceptionFilter)i;
		}
	}
	return (ExceptionFilter)-1;
}

dap::array<dap::ExceptionBreakpointsFilter> DebugExecutionManager::GetAllExceptionFilters()
{
	dap::array<dap::ExceptionBreakpointsFilter> filters;
	for (int i = 0; i < (int)ExceptionFilter::kMAX; i++)
	{
		dap::ExceptionBreakpointsFilter filter;
		filter.filter = exceptionFilters[i];
		filter.label = exceptionFilterDescriptions[i];
		filter.description = exceptionFilterDescriptions[i];
		filter.conditionDescription = exceptionFilterDescriptions[i];
		filter.def = true;
		filters.push_back(filter);
	}
	return filters;
}
}
