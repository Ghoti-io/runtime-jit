/*
 * SPDX-License-Identifier: LGPL-3.0-only
 *
 * Copyright (C) 2026 Corey Pennycuff
 *
 * This file is part of Ghoti.io Runtime-jit.
 *
 * Ghoti.io Runtime-jit is free software: you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public License version
 * 3 as published by the Free Software Foundation.
 *
 * Ghoti.io Runtime-jit is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser
 * General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/**
 * @file builder.h
 * @stability free
 *
 * The IR builder.
 *
 * The builder records; the verifier judges (verify.h). It checks only what it
 * cannot record without: the limits of ::GRJIT_Limits, and that there is a
 * current block. A register that does not exist, a branch to a missing block
 * or a frame state of the wrong length is recorded as given and refused by
 * ::grjit_function_verify, so that the verifier can be shown each of them.
 *
 * Every call returns a ::GRJIT_Result and, on failure, changes nothing (an
 * out-of-memory failure leaves the builder as it was). Operations are
 * appended to the *current* block, which ::grjit_builder_set_block chooses; a
 * new block does not become current.
 */

#ifndef GHOTI_IO_GRJIT_BUILDER_H
#define GHOTI_IO_GRJIT_BUILDER_H

#include <ghoti.io/runtime-jit/macros.h>

#include <ghoti.io/runtime-jit/allocator.h>
#include <ghoti.io/runtime-jit/core.h>
#include <ghoti.io/runtime-jit/ir.h>
#include <ghoti.io/runtime-jit/limits.h>
#include <ghoti.io/runtime-jit/natives.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief A function under construction. Opaque. */
typedef struct GRJIT_Builder GRJIT_Builder;

/**
 * @brief Starts a function.
 *
 * @param name A name for the printer and for diagnostics; copied. May be
 *   NULL, which names it "function".
 * @param interp_slot_count The number of interpreter slots its frame states
 *   describe.
 * @param limits The caps; NULL for the defaults.
 * @param allocator The allocator for the function; NULL for the default. It
 *   must outlive the function.
 * @param out_builder Receives the builder, only on success.
 * @return ::GRJIT_OK, ::GRJIT_ERR_INVALID for a NULL output, ::GRJIT_ERR_OOM.
 */
GRJIT_API GRJIT_Result grjit_builder_create(const char * name,
    size_t interp_slot_count, const GRJIT_Limits * limits,
    const GRJIT_Allocator * allocator, GRJIT_Builder ** out_builder);

/**
 * @brief Frees a builder and, if it was never finished, its function.
 *
 * @param builder The builder; NULL is ignored.
 */
GRJIT_API void grjit_builder_destroy(GRJIT_Builder * builder);

/**
 * @brief Ends construction and hands the function to the caller.
 *
 * On success the builder is destroyed and must not be used again; the
 * function is the caller's, freed with ::grjit_function_destroy. On failure
 * nothing changes.
 *
 * @param builder The builder.
 * @param out_function Receives the function, only on success.
 * @return ::GRJIT_OK or ::GRJIT_ERR_INVALID.
 */
GRJIT_API GRJIT_Result grjit_builder_finish(
    GRJIT_Builder * builder, GRJIT_Function ** out_function);

/**
 * @brief Declares the next parameter, which arrives as a 64-bit word.
 *
 * Parameters are the first registers, so this is refused with
 * ::GRJIT_ERR_INVALID once any other register exists.
 *
 * @param type ::GRJIT_TYPE_I64, ::GRJIT_TYPE_I32, ::GRJIT_TYPE_REF or
 *   ::GRJIT_TYPE_PTR. An `I32` parameter arrives as the low 32 bits of its word.
 * @param out_vreg Receives the register, only on success.
 * @return ::GRJIT_OK, ::GRJIT_ERR_INVALID, ::GRJIT_ERR_LIMIT or
 *   ::GRJIT_ERR_OOM.
 */
GRJIT_API GRJIT_Result grjit_builder_param(
    GRJIT_Builder * builder, GRJIT_Type type, GRJIT_VReg * out_vreg);

/** @brief Declares a register. Same results as ::grjit_builder_param. */
GRJIT_API GRJIT_Result grjit_builder_vreg(
    GRJIT_Builder * builder, GRJIT_Type type, GRJIT_VReg * out_vreg);

/**
 * @brief Declares `vreg` a derived pointer: `base + delta`.
 *
 * `vreg` should be a ::GRJIT_TYPE_PTR and `base` a ::GRJIT_TYPE_REF; the
 * verifier refuses otherwise, and refuses a site at which `vreg` is live and
 * `base` is not.
 *
 * @return ::GRJIT_OK, or ::GRJIT_ERR_INVALID for a register that does not
 *   exist.
 */
GRJIT_API GRJIT_Result grjit_builder_derived(GRJIT_Builder * builder,
    GRJIT_VReg vreg, GRJIT_VReg base, int64_t delta);

/**
 * @brief Adds a block. The first one is the entry. It does not become
 *   current.
 *
 * @return ::GRJIT_OK, ::GRJIT_ERR_LIMIT or ::GRJIT_ERR_OOM.
 */
GRJIT_API GRJIT_Result grjit_builder_block(
    GRJIT_Builder * builder, GRJIT_BlockId * out_block);

/** @brief Makes `block` current. ::GRJIT_ERR_INVALID if it does not exist. */
GRJIT_API GRJIT_Result grjit_builder_set_block(
    GRJIT_Builder * builder, GRJIT_BlockId block);

/**
 * @brief Makes the function *callable* (AD-28): other compiled functions can
 *   call it directly, and it can call them.
 *
 * A callable function has, besides the entry of ::grjit_code_entry, an
 * *internal entry* (::grjit_code_internal_entry) that uses the internal calling
 * convention, and the entry adapts to it. Without this a function is compiled
 * exactly as before and may not contain `CALL_SLOT`, `CALL_PTR`, `TAIL_CALL_SLOT` or
 * `TAIL_CALL_PTR`. `hooks` is
 * copied; its `deopt` is required, and its other members as the function's
 * operations need (the verifier says which). `result_count` is the callable's
 * declared result shape, including when no return is reachable (for example,
 * a function that always traps). Every reachable return and tail call must
 * agree with it.
 *
 * @return ::GRJIT_OK, ::GRJIT_ERR_INVALID for NULL, or ::GRJIT_ERR_LIMIT when
 *   `result_count` exceeds the builder's result limit.
 */
GRJIT_API GRJIT_Result grjit_builder_set_callable(
    GRJIT_Builder * builder, const GRJIT_CallHooks * hooks,
    size_t result_count);

/**
 * @brief Names a callable function for the engine's calls to it: the token a
 *   `CALL_SLOT`, `CALL_PTR` or tail call that means this function passes as `callee`.
 *
 * The token and the parameter count are written before the internal entry, and
 * a call through a code pointer refuses, at run time, a target whose token is
 * not the call's `callee` or whose parameter count is not the call's argument
 * count (so a call can never be entered with the wrong number of arguments,
 * which would corrupt the stack, or into the wrong function, which a chain
 * rebuild would then misread). ::grjit_entry_slot_install makes the same check
 * when code is installed in a slot. If the token fits in 32 bits, it also
 * supplies the default runtime-core guest-frame function ID unless that ID
 * was set explicitly. A module-qualified token requires an explicit guest
 * function ID when frame states are present. The default is zero.
 *
 * @return ::GRJIT_OK, or ::GRJIT_ERR_INVALID for NULL.
 */
GRJIT_API GRJIT_Result grjit_builder_set_token(GRJIT_Builder * builder, uint64_t token);

/**
 * @brief Sets the runtime-core guest-frame function ID represented by this
 *   code's frame states. This is distinct from the opaque 64-bit poll identity.
 *
 * Engines that rebuild or pair compiled frames with runtime-core guest frames
 * may set this when the guest function ID differs from the 32-bit token default,
 * and must set it for module-qualified tokens. This is distinct from the opaque
 * 64-bit poll identity. The default is the token when it fits in 32 bits, or
 * zero until explicitly set for a module-qualified token.
 */
GRJIT_API GRJIT_Result grjit_builder_set_guest_function(
    GRJIT_Builder * builder, uint32_t guest_function);

/**
 * @brief Gives the function the table its `CALL_NATIVE` operations name
 *   (natives.h).
 *
 * The function keeps the pointer, not a copy: the table must outlive the function's
 * verification and compilation (the compiled code copies what it needs and does
 * not name the table again). The natives it describes must outlive the code. May
 * be set once and changed before the function is finished; a native call with no
 * table is refused by the verifier.
 *
 * @return ::GRJIT_OK, or ::GRJIT_ERR_INVALID for a NULL builder.
 */
GRJIT_API GRJIT_Result grjit_builder_set_natives(
    GRJIT_Builder * builder, const GRJIT_NativeTable * table);

/** @brief Declares the poll slow-path helper that `POLL` calls. */
GRJIT_API GRJIT_Result grjit_builder_set_poll_helper(
    GRJIT_Builder * builder, GRJIT_PollHelper helper);

/**
 * @brief `dst = imm`. For an `I32` destination `imm` must lie in `[INT32_MIN, UINT32_MAX]` (either
 *   spelling of a 32-bit pattern, which is stored zero-extended); the verifier refuses another. For
 *   an `F64` destination `imm` is the bit pattern of the double; for an `F32` one it is the 32-bit
 *   pattern of the float and must lie in `[0, UINT32_MAX]` (it has one spelling).
 */
GRJIT_API GRJIT_Result grjit_builder_const(
    GRJIT_Builder * builder, GRJIT_VReg dst, int64_t imm);

/**
 * @brief `dst = src`. An `I32` moves only into an `I32`, from an `I32` register or a 32-bit
 *   immediate; no other pair of types changes (use ::grjit_builder_bitcast, or ::GRJIT_OP_WRAP and
 *   the extensions between `I32` and `I64`). The same for a float: an `F32` moves only into an `F32`,
 *   an `F64` into an `F64`, from a register of the type or an immediate that is the bit pattern
 *   (::GRJIT_OP_REINTERPRET changes between a float and an integer).
 */
GRJIT_API GRJIT_Result grjit_builder_move(
    GRJIT_Builder * builder, GRJIT_VReg dst, GRJIT_Operand src);

/**
 * @brief `dst = src`, reinterpreted: copies the word between two registers of
 *   any of the types `I64`, `REF` and `PTR`.
 *
 * `MOVE` keeps refusing a change of type; this is the one operation that
 * changes it. It is not a conversion: the 64 bits are the same. A bitcast from
 * a `REF` to an `I64` never makes the computed value a reference, and the
 * destination's type is what decides whether a stack map names it. Neither the source
 * nor the destination may be an `I32`: the source is refused (its word is a 32-bit value,
 * not bits of another type), and so is an `I32` destination, which would not be
 * zero-extended. Convert with ::GRJIT_OP_WRAP, ::GRJIT_OP_EXTEND_S or ::GRJIT_OP_EXTEND_U. A float is
 * refused the same way, in either position: ::GRJIT_OP_REINTERPRET is the operation that gives its bits
 * to an integer register and takes them back.
 */
GRJIT_API GRJIT_Result grjit_builder_bitcast(
    GRJIT_Builder * builder, GRJIT_VReg dst, GRJIT_VReg src);

/**
 * @brief `dst = a op b` for ADD, SUB, MUL, AND, OR, XOR, SHL, SHR, SAR, ROTL,
 *   ROTR, DIV_S, DIV_U, REM_S, REM_U, and the float operations FADD, FSUB, FMUL, FDIV, FMIN, FMAX and
 *   FCOPYSIGN (float registers of the destination's type; an immediate is the operand's bit pattern).
 *
 * The width is the destination's (ir.h). The four divisions are *partial*: build
 * the guards in front of them with ::grjit_builder_guard, or the verifier
 * refuses the function. The builder adds nothing of its own.
 *
 * @return ::GRJIT_ERR_INVALID for another kind.
 */
GRJIT_API GRJIT_Result grjit_builder_binary(GRJIT_Builder * builder,
    GRJIT_OpKind kind, GRJIT_VReg dst, GRJIT_Operand a, GRJIT_Operand b);

/**
 * @brief `dst = op a` for NEG, NOT, CLZ, CTZ, POPCNT, EXT8_S, EXT16_S, EXT32_S,
 *   WRAP, EXTEND_S, EXTEND_U, and the float operations FNEG, FABS, FSQRT, FCEIL, FFLOOR, FTRUNC,
 *   FNEAREST, CONVERT_S, CONVERT_U, TRUNC_S, TRUNC_U, TRUNC_SAT_S, TRUNC_SAT_U, DEMOTE, PROMOTE and
 *   REINTERPRET. The source of a conversion is a register. TRUNC_S and TRUNC_U are *partial*: build the
 *   guards in front of them with ::grjit_builder_guard (a NaN guard `CMP EQ x, x` and a range guard, see
 *   ::GRJIT_OP_TRUNC_S), or the verifier refuses the function. The builder adds nothing of its own.
 *
 * @return ::GRJIT_ERR_INVALID for another kind.
 */
GRJIT_API GRJIT_Result grjit_builder_unary(
    GRJIT_Builder * builder, GRJIT_OpKind kind, GRJIT_VReg dst, GRJIT_Operand a);

/**
 * @brief `dst = (a cmp b) ? 1 : 0`.
 *
 * The width of the comparison is that of its register operands: two `I32` operands (an
 * immediate is read as its low 32 bits) compare as 32-bit numbers, the signed conditions
 * reading them as signed; otherwise it is 64 bits. `dst` is an `I64` or an `I32` register
 * (`i64.lt_s` answers an `i32` in WebAssembly). `eqz` is `EQ` against `#0`. An `I32` and an
 * `I64` operand are not compared. Two float registers of one width (an immediate is its bit pattern)
 * are compared with `EQ`, `NE`, `LT`, `LE`, `GT` or `GE` only, ordered: false for a NaN, except `NE`.
 */
GRJIT_API GRJIT_Result grjit_builder_cmp(GRJIT_Builder * builder,
    GRJIT_Cmp cmp, GRJIT_VReg dst, GRJIT_Operand a, GRJIT_Operand b);

/**
 * @brief `dst = load of width_bits at base + disp`, zero- or sign-extended.
 *
 * @param width_bits 8, 16, 32 or 64 (the verifier refuses others).
 * @param sign_extend True for `LOAD_S`. An `F32` destination takes a zero-extending load of exactly 32
 *   bits and an `F64` one of exactly 64. An `I32` destination takes a zero-extending load
 *   of 8, 16 or 32 bits only (a sign-extending or 64-bit load would leave its upper half
 *   non-zero), and the verifier refuses the others. A `REF` destination takes a
 *   zero-extending 64-bit load only: a narrower or sign-extended word is not a
 *   reference. The base is a `PTR` or a `REF` register.
 */
GRJIT_API GRJIT_Result grjit_builder_load(GRJIT_Builder * builder,
    GRJIT_VReg dst, GRJIT_VReg base, int32_t disp, uint32_t width_bits,
    bool sign_extend);

/** @brief Stores the low `width_bits` of `value` at `base + disp`. `value` may be an `I32`. */
GRJIT_API GRJIT_Result grjit_builder_store(GRJIT_Builder * builder,
    GRJIT_VReg base, int32_t disp, uint32_t width_bits, GRJIT_Operand value);

/** @brief `dst =` the active language environment/instance pointer passed to this entry.
 * The environment is an opaque, stable, nonmoving host pointer for the duration of
 * every compiled activation that receives it. It is not a GC root. */
GRJIT_API GRJIT_Result grjit_builder_instance(GRJIT_Builder * builder,
    GRJIT_VReg dst);

/** @brief Indexed load/store address: base + index * scale + displacement.
 * `base` is a PTR; `index` is I32 or I64. An I32 index is zero-extended to
 * pointer width before multiplication. `scale` is a byte multiplier of 1, 2,
 * 4 or 8. Address arithmetic wraps modulo pointer width; these operations do
 * not add bounds checks or trap behavior. */
GRJIT_API GRJIT_Result grjit_builder_load_indexed(GRJIT_Builder * builder,
    GRJIT_VReg dst, GRJIT_VReg base, GRJIT_VReg index, uint8_t scale,
    int32_t disp, uint32_t width_bits, bool sign_extend);
GRJIT_API GRJIT_Result grjit_builder_store_indexed(GRJIT_Builder * builder,
    GRJIT_VReg base, GRJIT_VReg index, uint8_t scale, int32_t disp,
    uint32_t width_bits, GRJIT_Operand value);

/**
 * @brief Calls the native helper at `address` with integer, pointer or float
 *   arguments (x86-64 SysV; the other backends refuse a float here).
 *
 * An argument is a register of any type or an immediate: a plain immediate is integer-class, and a
 * float immediate is the typed ::grjit_operand_f32_imm or ::grjit_operand_f64_imm (a plain one has no
 * class to pass it by). The integer-class arguments take the integer registers in order and the
 * float ones `xmm0` to `xmm7` in order, among themselves; a float `dst` is taken from `xmm0`.
 *
 * A `GRJIT_CALL_NO_GC` call carries no frame state (`state_slots` is
 * ignored). A `GRJIT_CALL_GC_POINT` call is a site of kind `site_kind` and
 * carries `identity` and the `state_count` slots in `state_slots`, copied.
 *
 * @param dst The result register, or ::GRJIT_NO_VREG for none.
 * @param address The helper's absolute address.
 * @param attr Whether the helper can reach a GC point.
 * @param site_kind One of the five GC-point kinds, for a GC-point call.
 * @param args The arguments, copied.
 * @param arg_count How many; more than the limit is ::GRJIT_ERR_LIMIT.
 * @return ::GRJIT_OK, ::GRJIT_ERR_INVALID, ::GRJIT_ERR_LIMIT or
 *   ::GRJIT_ERR_OOM.
 */
GRJIT_API GRJIT_Result grjit_builder_call(GRJIT_Builder * builder,
    GRJIT_VReg dst, uint64_t address, GRJIT_CallAttr attr,
    GRCORE_CodeSiteKind site_kind, const GRJIT_Operand * args,
    size_t arg_count, GRCORE_PollIdentity identity,
    const GRJIT_FrameSlot * state_slots, size_t state_count);

/**
 * @brief Calls a compiled function through its entry slot.
 *
 * Only in a callable function. The call loads the slot's entry word: compiled
 * code is called directly; an empty slot asks the `compile` hook; a refused
 * one exits. See ::GRJIT_CallHooks for the order and what each hook does.
 * This convenience form explicitly inherits the active caller environment;
 * use the `_env` form when the callee needs a different environment.
 *
 * @param dst The result register of any type, or ::GRJIT_NO_VREG for none.
 * @param slot_address The address of a `GRCORE_EntrySlot`'s `entry` word
 *   (`&slot->entry`), which does not move for the life of the context.
 * @param callee The engine's token for the callee, passed to the hooks.
 * @param args The arguments, copied; at most
 *   `GRJIT_Limits::max_guest_call_arguments`.
 * @param identity The poll identity of `state`: where the guest frame is while
 *   the callee runs.
 * @param state_slots That frame state (copied), `state_count` of them.
 * @param exit_identity The poll identity of the exit state.
 * @param exit_slots The frame state of an exit before the call (copied).
 * @return ::GRJIT_OK, ::GRJIT_ERR_INVALID, ::GRJIT_ERR_LIMIT or
 *   ::GRJIT_ERR_OOM.
 */
GRJIT_API GRJIT_Result grjit_builder_call_slot(GRJIT_Builder * builder,
    GRJIT_VReg dst, uint64_t slot_address, uint64_t callee,
    const GRJIT_Operand * args, size_t arg_count, GRCORE_PollIdentity identity,
    const GRJIT_FrameSlot * state_slots, size_t state_count,
    GRCORE_PollIdentity exit_identity, const GRJIT_FrameSlot * exit_slots,
    size_t exit_count);

/** Multi-result form of ::grjit_builder_call_slot. Results use the internal
 * convention: result zero is in the return register; remaining words are
 * copied from the call's result buffer. The buffer has `result_count - 1`
 * words and is owned by the caller for the duration of the call. */
GRJIT_API GRJIT_Result grjit_builder_call_slot_results(GRJIT_Builder * builder,
    const GRJIT_VReg * results, size_t result_count, uint64_t slot_address,
    uint64_t callee, const GRJIT_Operand * args, size_t arg_count,
    GRCORE_PollIdentity identity, const GRJIT_FrameSlot * state_slots,
    size_t state_count, GRCORE_PollIdentity exit_identity,
    const GRJIT_FrameSlot * exit_slots, size_t exit_count);

/** A matching exception enters `landing_block` with the caller's pre-call
 * state restored. Call result registers are not assigned on this exceptional
 * edge; they are assigned only when the callee returns normally. The landing
 * block may also have ordinary control-flow predecessors, whose values are
 * checked independently by the verifier. */
GRJIT_API GRJIT_Result grjit_builder_call_slot_catch_results(GRJIT_Builder * builder,
    const GRJIT_VReg * results, size_t result_count, uint64_t slot_address,
    uint64_t callee, const GRJIT_Operand * args, size_t arg_count,
    GRCORE_PollIdentity identity, const GRJIT_FrameSlot * state_slots,
    size_t state_count, GRCORE_PollIdentity exit_identity,
    const GRJIT_FrameSlot * exit_slots, size_t exit_count,
    GRJIT_BlockId landing_block);

/** Catching variant with an explicit callee environment. */
GRJIT_API GRJIT_Result grjit_builder_call_slot_catch_results_env(
    GRJIT_Builder * builder, const GRJIT_VReg * results, size_t result_count,
    uint64_t slot_address, uint64_t callee, GRJIT_Operand environment,
    const GRJIT_Operand * args, size_t arg_count,
    GRCORE_PollIdentity identity, const GRJIT_FrameSlot * state_slots,
    size_t state_count, GRCORE_PollIdentity exit_identity,
    const GRJIT_FrameSlot * exit_slots, size_t exit_count,
    GRJIT_BlockId landing_block);

/** Variant that supplies the callee's opaque environment explicitly. */
GRJIT_API GRJIT_Result grjit_builder_call_slot_results_env(GRJIT_Builder * builder,
    const GRJIT_VReg * results, size_t result_count, uint64_t slot_address,
    uint64_t callee, GRJIT_Operand environment, const GRJIT_Operand * args,
    size_t arg_count, GRCORE_PollIdentity identity,
    const GRJIT_FrameSlot * state_slots, size_t state_count,
    GRCORE_PollIdentity exit_identity, const GRJIT_FrameSlot * exit_slots,
    size_t exit_count);
GRJIT_API GRJIT_Result grjit_builder_call_slot_operand_results_env(
    GRJIT_Builder * builder, const GRJIT_VReg * results, size_t result_count,
    GRJIT_Operand slot_entry_address, uint64_t callee,
    GRJIT_Operand environment, const GRJIT_Operand * args, size_t arg_count,
    GRCORE_PollIdentity identity, const GRJIT_FrameSlot * state_slots,
    size_t state_count, GRCORE_PollIdentity exit_identity,
    const GRJIT_FrameSlot * exit_slots, size_t exit_count);

/** Dynamic token and slot form. The i64 token is passed to compile/push and
 * must identify the code held by the supplied entry slot. The engine owns
 * that association; the verifier checks the token operand's type and use. */
GRJIT_API GRJIT_Result grjit_builder_call_slot_dynamic_results_env(
    GRJIT_Builder * builder, const GRJIT_VReg * results, size_t result_count,
    GRJIT_Operand slot_entry_address, GRJIT_Operand callee_token,
    GRJIT_Operand environment, const GRJIT_Operand * args, size_t arg_count,
    GRCORE_PollIdentity identity, const GRJIT_FrameSlot * state_slots,
    size_t state_count, GRCORE_PollIdentity exit_identity,
    const GRJIT_FrameSlot * exit_slots, size_t exit_count);

/** Dynamic-slot call with an exception landing. The token and entry address
 * are both supplied at runtime; the landing receives the pre-call values. */
GRJIT_API GRJIT_Result grjit_builder_call_slot_dynamic_catch_results_env(
    GRJIT_Builder * builder, const GRJIT_VReg * results, size_t result_count,
    GRJIT_Operand slot_entry_address, GRJIT_Operand callee_token,
    GRJIT_Operand environment, const GRJIT_Operand * args, size_t arg_count,
    GRCORE_PollIdentity identity, const GRJIT_FrameSlot * state_slots,
    size_t state_count, GRCORE_PollIdentity exit_identity,
    const GRJIT_FrameSlot * exit_slots, size_t exit_count,
    GRJIT_BlockId landing_block);

/** Dynamic-slot catching variant with an explicit callee environment. */
GRJIT_API GRJIT_Result grjit_builder_call_slot_operand_catch_results_env(
    GRJIT_Builder * builder, const GRJIT_VReg * results, size_t result_count,
    GRJIT_Operand slot_entry_address, uint64_t callee,
    GRJIT_Operand environment, const GRJIT_Operand * args, size_t arg_count,
    GRCORE_PollIdentity identity, const GRJIT_FrameSlot * state_slots,
    size_t state_count, GRCORE_PollIdentity exit_identity,
    const GRJIT_FrameSlot * exit_slots, size_t exit_count,
    GRJIT_BlockId landing_block);

/**
 * @brief Calls a compiled function through a code pointer.
 *
 * Only in a callable function. `target` is a register (a `ptr`) or an immediate
 * holding the *internal entry* of registered compiled code
 * (::grjit_code_internal_entry). There is no slot and no compile-at-call: the
 * call checks at run time that the target is the internal entry of code that is
 * registered in the context (`grcore_code_lookup`), and exits through the exit
 * state if it is not, so an address that is not compiled code is never
 * entered. The rest is as ::grjit_builder_call_slot.
 */
GRJIT_API GRJIT_Result grjit_builder_call_ptr(GRJIT_Builder * builder,
    GRJIT_VReg dst, GRJIT_Operand target, uint64_t callee,
    const GRJIT_Operand * args, size_t arg_count, GRCORE_PollIdentity identity,
    const GRJIT_FrameSlot * state_slots, size_t state_count,
    GRCORE_PollIdentity exit_identity, const GRJIT_FrameSlot * exit_slots,
    size_t exit_count);

/** Multi-result form of ::grjit_builder_call_ptr; see
 * ::grjit_builder_call_slot_results for the result-buffer convention. */
GRJIT_API GRJIT_Result grjit_builder_call_ptr_results(GRJIT_Builder * builder,
    const GRJIT_VReg * results, size_t result_count, GRJIT_Operand target,
    uint64_t callee, const GRJIT_Operand * args, size_t arg_count,
    GRCORE_PollIdentity identity, const GRJIT_FrameSlot * state_slots,
    size_t state_count, GRCORE_PollIdentity exit_identity,
    const GRJIT_FrameSlot * exit_slots, size_t exit_count);

GRJIT_API GRJIT_Result grjit_builder_call_ptr_catch_results(GRJIT_Builder * builder,
    const GRJIT_VReg * results, size_t result_count, GRJIT_Operand target,
    uint64_t callee, const GRJIT_Operand * args, size_t arg_count,
    GRCORE_PollIdentity identity, const GRJIT_FrameSlot * state_slots,
    size_t state_count, GRCORE_PollIdentity exit_identity,
    const GRJIT_FrameSlot * exit_slots, size_t exit_count,
    GRJIT_BlockId landing_block);

/** Catching variant with an explicit callee environment. */
GRJIT_API GRJIT_Result grjit_builder_call_ptr_catch_results_env(
    GRJIT_Builder * builder, const GRJIT_VReg * results, size_t result_count,
    GRJIT_Operand target, uint64_t callee, GRJIT_Operand environment,
    const GRJIT_Operand * args, size_t arg_count,
    GRCORE_PollIdentity identity, const GRJIT_FrameSlot * state_slots,
    size_t state_count, GRCORE_PollIdentity exit_identity,
    const GRJIT_FrameSlot * exit_slots, size_t exit_count,
    GRJIT_BlockId landing_block);

/** Variant that supplies the callee's opaque environment explicitly. */
GRJIT_API GRJIT_Result grjit_builder_call_ptr_results_env(GRJIT_Builder * builder,
    const GRJIT_VReg * results, size_t result_count, GRJIT_Operand target,
    uint64_t callee, GRJIT_Operand environment, const GRJIT_Operand * args,
    size_t arg_count, GRCORE_PollIdentity identity,
    const GRJIT_FrameSlot * state_slots, size_t state_count,
    GRCORE_PollIdentity exit_identity, const GRJIT_FrameSlot * exit_slots,
    size_t exit_count);

/**
 * @brief A tail call through an entry slot: ends the block.
 *
 * Only in a callable function with the `tail`, `compile` and `deopt` hooks. The
 * callee replaces this function's frame, native and guest, and returns to this
 * function's caller; nothing after it runs. The slot is dispatched as in
 * ::grjit_builder_call_slot (compiled: entered; empty: compiled at the call;
 * refused: an exit). The IR declares no signature, so the library does not check
 * that the arguments suit the callee or that its result suits this function's
 * callers: what a tail call is held to at run time is the callee's token and
 * parameter count, which the slot's binding checks, and agreement of types is the
 * engine's compiler's, as for a call. `result_count` is the callee's result
 * arity; it must match this function's other return paths and the target's entry
 * signature. The tail hook receives it and must refuse a target whose result
 * arity differs.
 *
 * @param slot_address The address of a `GRCORE_EntrySlot`'s `entry` word.
 * @param callee The engine's token for the callee, passed to the hooks.
 * @param args The arguments, copied; each a register or an immediate; at most
 *   `GRJIT_Limits::max_guest_call_arguments`.
 * @param identity The poll identity of `state_slots`: this function's guest frame
 *   as it stands until the `tail` hook replaces it, which is also the exit's.
 * @param state_slots That frame state (copied), `state_count` of them.
 * @return ::GRJIT_OK, ::GRJIT_ERR_INVALID, ::GRJIT_ERR_LIMIT or
 *   ::GRJIT_ERR_OOM.
 */
GRJIT_API GRJIT_Result grjit_builder_tail_call_slot(GRJIT_Builder * builder,
    uint64_t slot_address, uint64_t callee, size_t result_count,
    const GRJIT_Operand * args,
    size_t arg_count, GRCORE_PollIdentity identity,
    const GRJIT_FrameSlot * state_slots, size_t state_count);
GRJIT_API GRJIT_Result grjit_builder_tail_call_slot_env(GRJIT_Builder * builder,
    uint64_t slot_address, uint64_t callee, size_t result_count,
    GRJIT_Operand environment,
    const GRJIT_Operand * args, size_t arg_count,
    GRCORE_PollIdentity identity, const GRJIT_FrameSlot * state_slots,
    size_t state_count);
/** Dynamic-token tail call through an engine-owned entry slot. */
GRJIT_API GRJIT_Result grjit_builder_tail_call_slot_dynamic_env(
    GRJIT_Builder * builder, GRJIT_Operand slot_entry_address,
    GRJIT_Operand callee_token, size_t result_count,
    GRJIT_Operand environment, const GRJIT_Operand * args, size_t arg_count,
    GRCORE_PollIdentity identity, const GRJIT_FrameSlot * state_slots,
    size_t state_count);

/**
 * @brief A tail call through a code pointer: ends the block.
 *
 * `target` is a `ptr` register or a non-null immediate holding the internal entry
 * of registered compiled code, checked at run time as for
 * ::grjit_builder_call_ptr (registered, not retired, tagged with `callee`'s token,
 * argument count, and `result_count`); a target that fails is an exit. Otherwise as
 * ::grjit_builder_tail_call_slot.
 */
GRJIT_API GRJIT_Result grjit_builder_tail_call_ptr(GRJIT_Builder * builder,
    GRJIT_Operand target, uint64_t callee, size_t result_count,
    const GRJIT_Operand * args,
    size_t arg_count, GRCORE_PollIdentity identity,
    const GRJIT_FrameSlot * state_slots, size_t state_count);
GRJIT_API GRJIT_Result grjit_builder_tail_call_ptr_env(GRJIT_Builder * builder,
    GRJIT_Operand target, uint64_t callee, size_t result_count,
    GRJIT_Operand environment,
    const GRJIT_Operand * args, size_t arg_count,
    GRCORE_PollIdentity identity, const GRJIT_FrameSlot * state_slots,
    size_t state_count);

/**
 * @brief Calls the registered native `id` (natives.h): a GC point, and no exit to
 *   the interpreter.
 *
 * Only in a callable function (which has the `deopt` hook) whose builder was given the
 * table (::grjit_builder_set_natives). The verifier refuses, naming the
 * operation: an id the table does not hold; a function that is not callable; an
 * argument count other than the descriptor's; a register argument whose type is
 * not the parameter's (an immediate is accepted for any type); a `dst` whose type
 * is not the result's, or a `dst` for a native with no result; a frame state of
 * the wrong length; an `after_state` missing when the descriptor says
 * ::GRJIT_NATIVE_STATUS, or given when it does not.
 *
 * @param dst The result register, or ::GRJIT_NO_VREG to discard it.
 * @param id The native's id in the table.
 * @param args The arguments, copied; each a register or an immediate; at most
 *   `GRJIT_Limits::max_native_arguments` (the context is not counted).
 * @param arg_count How many.
 * @param state The guest frame while the native runs, and the state of an exit
 *   before the call (copied).
 * @param after_state The guest frame with the call complete and its result in
 *   place, for the exit a non-zero status takes (copied); NULL for a native with
 *   no status.
 * @return ::GRJIT_OK, ::GRJIT_ERR_INVALID, ::GRJIT_ERR_LIMIT or ::GRJIT_ERR_OOM.
 */
GRJIT_API GRJIT_Result grjit_builder_call_native(GRJIT_Builder * builder,
    GRJIT_VReg dst, uint32_t id, const GRJIT_Operand * args, size_t arg_count,
    const GRJIT_FrameState * state, const GRJIT_FrameState * after_state);

/** @brief A poll, with its frame state (copied). */
GRJIT_API GRJIT_Result grjit_builder_poll(GRJIT_Builder * builder,
    GRCORE_PollIdentity identity, const GRJIT_FrameSlot * state_slots,
    size_t state_count);

/**
 * @brief A guard: if `cond` is zero, leave through a deopt exit described by
 *   the frame state (copied). `cond` may be an `I32` (its whole word is tested, and an `I32`
 *   is zero-extended). The guards of a division are written with this; see ::GRJIT_OP_DIV_S.
 */
GRJIT_API GRJIT_Result grjit_builder_guard(GRJIT_Builder * builder,
    GRJIT_Operand cond, GRCORE_PollIdentity identity,
    const GRJIT_FrameSlot * state_slots, size_t state_count);

/** @brief Jump to `target`. Terminates the block. */
GRJIT_API GRJIT_Result grjit_builder_br(
    GRJIT_Builder * builder, GRJIT_BlockId target);

/** @brief Jump to `then_block` if `cond` is non-zero, else `else_block`. `cond` may be an `I32`. */
GRJIT_API GRJIT_Result grjit_builder_br_if(GRJIT_Builder * builder,
    GRJIT_Operand cond, GRJIT_BlockId then_block, GRJIT_BlockId else_block);

/** @brief Terminates the block with an unsigned multi-way branch.
 * `index` must be an I32/I64 vreg or an unsigned immediate. An immediate is
 * interpreted as its unsigned 64-bit value; values outside the table select
 * `default_target`. */
GRJIT_API GRJIT_Result grjit_builder_br_table(GRJIT_Builder * builder,
    GRJIT_Operand index, const GRJIT_BlockId * targets, size_t target_count,
    GRJIT_BlockId default_target);

/** @brief Terminates with a typed Wasm trap exit. */
GRJIT_API GRJIT_Result grjit_builder_trap(GRJIT_Builder * builder,
    GRJIT_TrapKind kind);

/** @brief Return `value`, or nothing for ::grjit_operand_none. */
GRJIT_API GRJIT_Result grjit_builder_ret(
    GRJIT_Builder * builder, GRJIT_Operand value);

/** Return zero or several typed values. The first value uses the ordinary
 * return register; subsequent values are written to the caller's result buffer. */
GRJIT_API GRJIT_Result grjit_builder_ret_multi(
    GRJIT_Builder * builder, const GRJIT_Operand * values, size_t value_count);

/** @brief Propagate the engine's pending guest exception to the caller.
 * An uncaught rethrow reaches the public entry as ::GRJIT_EXIT_EXCEPTION;
 * the engine then cleans up the guest activations that remain on its stack. */
GRJIT_API GRJIT_Result grjit_builder_rethrow(GRJIT_Builder * builder);

#ifdef __cplusplus
}
#endif

#endif /* GHOTI_IO_GRJIT_BUILDER_H */
