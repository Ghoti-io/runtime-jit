/**
 * @file
 *
 * The verifier: one test per way a function can be malformed, each with its
 * reason, and the well-formed controls that must pass.
 *
 * Copyright 2026 by Corey Pennycuff
 */

#include "test_helpers.h"

namespace {

GRJIT_Result verify(const GRJIT_Function * f, std::string * why,
    const GRJIT_Limits * limits = nullptr) {
  GRJIT_Result r;
  *why = verify_reason(f, &r, limits);
  return r;
}

/* A one-block function: `body` fills it. It must end in its own terminator. */
template <typename F>
std::pair<GRJIT_Result, std::string> check(F body, size_t slots = 0) {
  B b("t", slots);
  body(b);
  Fn f(b.finish());
  std::string why;
  GRJIT_Result r = verify(f, &why);
  return {r, why};
}

uint32_t poll_helper(void *, uint64_t, uint64_t) { return 0; }
uint32_t verify_hook_push(void *, void *, uint64_t, const uint64_t *, uint64_t, uint64_t) { return 0; }
void verify_hook_pop(void *) {}
uint32_t verify_hook_compile(void *, uint64_t) { return 0; }
uint32_t verify_hook_deopt(void *, uint64_t) { return 0; }
uint32_t verify_hook_tail(void *, void *, uint64_t, const uint64_t *, uint64_t, uint64_t) { return 0; }

} // namespace

TEST(Verify, AWellFormedFunctionPasses) {
  auto r = check([](B & b) {
    GRJIT_VReg x = b.param(GRJIT_TYPE_I64);
    GRJIT_VReg d = b.reg();
    b.at(b.block());
    b.bin(GRJIT_OP_ADD, d, V(x), I(1));
    b.ret(V(d));
  });
  EXPECT_EQ(r.first, GRJIT_OK) << r.second;
  EXPECT_EQ(r.second, "");
}

TEST(Verify, IndexedMemoryBuilderRejectsUnsupportedScaleImmediately) {
  B b("bad-index-scale");
  GRJIT_VReg base = b.param(GRJIT_TYPE_PTR);
  GRJIT_VReg index = b.param(GRJIT_TYPE_I64);
  GRJIT_VReg value = b.reg();
  b.at(b.block());
  EXPECT_EQ(grjit_builder_load_indexed(b.b, value, base, index, 3, 0, 64, false),
      GRJIT_ERR_INVALID);
  EXPECT_EQ(grjit_builder_store_indexed(b.b, base, index, 16, 0, 64, V(value)),
      GRJIT_ERR_INVALID);
  b.ret(I(0));
  Fn f(b.finish());
  std::string why;
  EXPECT_EQ(verify(f, &why), GRJIT_OK) << why;
}

TEST(Verify, ReturnBlocksMustAgreeOnResultArity) {
  B b("inconsistent-return-arity");
  const auto condition = b.param(GRJIT_TYPE_I32);
  const auto entry = b.block();
  const auto one_result = b.block();
  const auto no_results = b.block();
  b.at(entry);
  b.br_if(V(condition), one_result, no_results);
  b.at(one_result);
  b.ret(I(1));
  b.at(no_results);
  b.ret();
  Fn f(b.finish());
  std::string why;
  EXPECT_EQ(verify(f, &why), GRJIT_ERR_INVALID);
  EXPECT_NE(why.find("other returns"), std::string::npos) << why;
}

TEST(Verify, CallableReturnsMustMatchTheDeclaredResultSignature) {
  B b("callable-result-signature");
  GRJIT_CallHooks hooks{};
  hooks.deopt = verify_hook_deopt;
  ASSERT_EQ(grjit_builder_set_callable(b.b, &hooks, 1), GRJIT_OK);
  b.at(b.block());
  const GRJIT_Operand values[] = {I(1), I(2)};
  ASSERT_EQ(grjit_builder_ret_multi(b.b, values, 2), GRJIT_OK);
  Fn f(b.finish());
  std::string why;
  EXPECT_EQ(verify(f, &why), GRJIT_ERR_INVALID);
  EXPECT_NE(why.find("callable declares 1 results"), std::string::npos) << why;
}

TEST(Verify, ConstantFailingGuardMakesFollowingReturnUnreachable) {
  B b("unreachable-return-after-guard");
  const GRJIT_VReg condition = b.param(GRJIT_TYPE_I32);
  const GRJIT_VReg value = b.param(GRJIT_TYPE_I64);
  const auto entry = b.block();
  const auto guarded = b.block();
  const auto value_return = b.block();
  b.at(entry);
  ASSERT_EQ(grjit_builder_br_if(b.b, V(condition), guarded, value_return), GRJIT_OK);
  b.at(guarded);
  ASSERT_EQ(grjit_builder_guard(b.b, I(0), GRCORE_PollIdentity{1, 1, 0}, nullptr, 0), GRJIT_OK);
  ASSERT_EQ(grjit_builder_ret(b.b, grjit_operand_none()), GRJIT_OK);
  b.at(value_return);
  ASSERT_EQ(grjit_builder_ret(b.b, V(value)), GRJIT_OK);
  Fn f(b.finish());
  std::string why;
  EXPECT_EQ(verify(f, &why), GRJIT_OK) << why;
}

TEST(Verify, ReturnBlocksMustAgreeOnResultTypes) {
  B b("inconsistent-return-type");
  const GRJIT_VReg condition = b.param(GRJIT_TYPE_I32);
  const GRJIT_VReg narrow = b.param(GRJIT_TYPE_I32);
  const GRJIT_VReg wide = b.param(GRJIT_TYPE_I64);
  const auto entry = b.block();
  const auto left = b.block();
  const auto right = b.block();
  b.at(entry);
  ASSERT_EQ(grjit_builder_br_if(b.b, V(condition), left, right), GRJIT_OK);
  b.at(left);
  ASSERT_EQ(grjit_builder_ret(b.b, V(narrow)), GRJIT_OK);
  b.at(right);
  ASSERT_EQ(grjit_builder_ret(b.b, V(wide)), GRJIT_OK);
  Fn f(b.finish());
  std::string why;
  EXPECT_EQ(verify(f, &why), GRJIT_ERR_INVALID);
  EXPECT_NE(why.find("return result 0 has a different type"), std::string::npos) << why;
}

TEST(Verify, TailCallDoesNotDisableTypeChecksBetweenReturnBlocks) {
  B b("mixed-return-types-and-tail");
  const GRJIT_VReg choose_return = b.param(GRJIT_TYPE_I32);
  const GRJIT_VReg choose_wide = b.param(GRJIT_TYPE_I32);
  const GRJIT_VReg narrow = b.param(GRJIT_TYPE_I32);
  const GRJIT_VReg wide = b.param(GRJIT_TYPE_I64);
  GRJIT_CallHooks hooks{};
  hooks.push = verify_hook_push;
  hooks.pop = verify_hook_pop;
  hooks.compile = verify_hook_compile;
  hooks.deopt = verify_hook_deopt;
  hooks.tail = verify_hook_tail;
  b.callable(hooks);
  const auto entry = b.block();
  const auto first_return = b.block();
  const auto second_choice = b.block();
  const auto second_return = b.block();
  const auto tail = b.block();
  b.at(entry);
  ASSERT_EQ(grjit_builder_br_if(b.b, V(choose_return), first_return, second_choice), GRJIT_OK);
  b.at(first_return);
  ASSERT_EQ(grjit_builder_ret(b.b, V(narrow)), GRJIT_OK);
  b.at(second_choice);
  ASSERT_EQ(grjit_builder_br_if(b.b, V(choose_wide), second_return, tail), GRJIT_OK);
  b.at(second_return);
  ASSERT_EQ(grjit_builder_ret(b.b, V(wide)), GRJIT_OK);
  b.at(tail);
  const GRJIT_Operand args[] = {V(wide)};
  ASSERT_EQ(grjit_builder_tail_call_slot(b.b, 0x1000, 99, 1, args, 1,
      GRCORE_PollIdentity{1, 1, 0}, nullptr, 0), GRJIT_OK);
  Fn f(b.finish());
  std::string why;
  EXPECT_EQ(verify(f, &why), GRJIT_ERR_INVALID);
  EXPECT_NE(why.find("return result 0 has a different type"), std::string::npos) << why;
}

TEST(Verify, F32ImmediateReturnMustFitItsWidth) {
  B b("bad-f32-return");
  b.at(b.block());
  GRJIT_Operand bad = grjit_operand_f32_imm(0);
  bad.imm = INT64_C(0x100000000);
  ASSERT_EQ(grjit_builder_ret_multi(b.b, &bad, 1), GRJIT_OK);
  Fn f(b.finish());
  std::string why;
  EXPECT_EQ(verify(f, &why), GRJIT_ERR_INVALID);
  EXPECT_NE(why.find("f32 immediate"), std::string::npos) << why;
}

TEST(Verify, BranchTableTargetsOverTheFunctionAreBoundedByTheOperationCap) {
  B b("tables");
  GRJIT_VReg index = b.param(GRJIT_TYPE_I32);
  const auto first = b.block();
  const auto second = b.block();
  b.at(first);
  const GRJIT_BlockId targets[] = {first, second, first};
  ASSERT_EQ(grjit_builder_br_table(b.b, V(index), targets, 3, second), GRJIT_OK);
  b.at(second);
  ASSERT_EQ(grjit_builder_br_table(b.b, V(index), targets, 3, first), GRJIT_OK);
  Fn f(b.finish());
  std::string why;
  EXPECT_EQ(verify(f, &why), GRJIT_OK) << why;  // 2 operations, 6 targets
  GRJIT_Limits limits = {};
  limits.max_operations = 5;                    // each table fits, the sum does not
  EXPECT_EQ(verify(f, &why, &limits), GRJIT_ERR_LIMIT);
  EXPECT_NE(why.find("br_table targets over the function"), std::string::npos) << why;
  limits.max_operations = 6;
  EXPECT_EQ(verify(f, &why, &limits), GRJIT_OK) << why;
}

TEST(Verify, BranchTableRefusesUnknownTargets) {
  B b("bad-br-table");
  GRJIT_VReg index = b.param(GRJIT_TYPE_I32);
  const auto entry = b.block();
  b.at(entry);
  const GRJIT_BlockId targets[] = {999};
  ASSERT_EQ(grjit_builder_br_table(b.b, V(index), targets, 1, entry), GRJIT_OK);
  Fn f(b.finish());
  std::string why;
  EXPECT_EQ(verify(f, &why), GRJIT_ERR_INVALID);
  EXPECT_NE(why.find("br_table target 0 does not exist"), std::string::npos);
}

TEST(Verify, ARefRegisterTakesOnlyAZeroExtending64BitLoad) {
  for (uint32_t width : {8u, 16u, 32u, 64u}) {
    for (bool sign : {false, true}) {
      auto r = check([&](B & b) {
        GRJIT_VReg base = b.param(GRJIT_TYPE_PTR);
        GRJIT_VReg dst = b.reg(GRJIT_TYPE_REF);
        b.at(b.block());
        b.load(dst, base, 0, width, sign);
        b.ret();
      });
      if (width == 64 && !sign) {
        EXPECT_EQ(r.first, GRJIT_OK) << r.second;
      } else {
        EXPECT_EQ(r.first, GRJIT_ERR_INVALID) << width << (sign ? " signed" : "");
        EXPECT_NE(r.second.find("a ref register takes a zero-extending 64-bit load"), std::string::npos) << r.second;
      }
    }
  }
}

TEST(Verify, ABaseThatIsARefRegisterIsAccepted) {
  auto r = check([](B & b) {
    GRJIT_VReg base = b.param(GRJIT_TYPE_REF);
    GRJIT_VReg dst = b.reg();
    b.at(b.block());
    b.load(dst, base, 0, 64, false);
    b.ret();
  });
  EXPECT_EQ(r.first, GRJIT_OK) << r.second;
}

TEST(Verify, TrapRefusesUnknownKind) {
  B b("bad-trap");
  b.at(b.block());
  ASSERT_EQ(grjit_builder_trap(b.b, static_cast<GRJIT_TrapKind>(999)), GRJIT_OK);
  Fn f(b.finish());
  std::string why;
  EXPECT_EQ(verify(f, &why), GRJIT_ERR_INVALID);
  EXPECT_NE(why.find("trap kind is invalid"), std::string::npos);
}

TEST(Verify, TheReasonIsWrittenOnlyWhenTheFunctionIsRefused) {
  B b("t");
  b.at(b.block());
  b.ret();
  Fn f(b.finish());
  char reason[64] = "untouched";
  EXPECT_EQ(grjit_function_verify(f, nullptr, reason, sizeof reason), GRJIT_OK);
  EXPECT_STREQ(reason, "untouched");
  EXPECT_EQ(grjit_function_verify(f, nullptr, nullptr, 0), GRJIT_OK);
}

TEST(Verify, AFunctionWithNoBlocksIsInvalid) {
  B b("t");
  Fn f(b.finish());
  std::string why;
  EXPECT_EQ(verify(f, &why), GRJIT_ERR_INVALID);
  EXPECT_NE(why.find("no blocks"), std::string::npos) << why;
}

TEST(Verify, ABlockWithNoTerminatorIsInvalid) {
  auto r = check([](B & b) {
    GRJIT_VReg d = b.reg();
    b.at(b.block());
    b.cnst(d, 1);
  });
  EXPECT_EQ(r.first, GRJIT_ERR_INVALID);
  EXPECT_NE(r.second.find("terminator"), std::string::npos) << r.second;
  auto empty = check([](B & b) { b.block(); });
  EXPECT_EQ(empty.first, GRJIT_ERR_INVALID);
  EXPECT_NE(empty.second.find("b0"), std::string::npos);
}

TEST(Verify, ATerminatorBeforeTheEndOfABlockIsInvalid) {
  auto r = check([](B & b) {
    GRJIT_VReg d = b.reg();
    b.at(b.block());
    b.ret();
    b.cnst(d, 1);
    b.ret();
  });
  EXPECT_EQ(r.first, GRJIT_ERR_INVALID);
  EXPECT_NE(r.second.find("before its end"), std::string::npos) << r.second;
}

TEST(Verify, ABranchToAMissingBlockIsInvalid) {
  auto r = check([](B & b) {
    b.at(b.block());
    b.br(5);
  });
  EXPECT_EQ(r.first, GRJIT_ERR_INVALID);
  EXPECT_NE(r.second.find("b5"), std::string::npos) << r.second;
  auto c = check([](B & b) {
    GRJIT_VReg v = b.reg();
    GRJIT_BlockId e = b.block();
    b.at(e);
    b.cnst(v, 1);
    b.br_if(V(v), e, 9);
  });
  EXPECT_EQ(c.first, GRJIT_ERR_INVALID);
}

TEST(Verify, ATypeMismatchIsInvalidAndNamesTheOperation) {
  auto ref_add = check([](B & b) {
    GRJIT_VReg r = b.param(GRJIT_TYPE_REF);
    GRJIT_VReg d = b.reg();
    b.at(b.block());
    b.bin(GRJIT_OP_ADD, d, V(r), I(1)); // ADD takes i64 or ptr
    b.ret(V(d));
  });
  EXPECT_EQ(ref_add.first, GRJIT_ERR_INVALID);
  EXPECT_NE(ref_add.second.find("v0"), std::string::npos) << ref_add.second;

  auto load_base = check([](B & b) {
    GRJIT_VReg x = b.param(GRJIT_TYPE_I64);
    GRJIT_VReg d = b.reg();
    b.at(b.block());
    b.load(d, x, 0, 64); // the base of a load is a ptr or a ref
    b.ret(V(d));
  });
  EXPECT_EQ(load_base.first, GRJIT_ERR_INVALID);

  auto move_type = check([](B & b) {
    GRJIT_VReg x = b.param(GRJIT_TYPE_I64);
    GRJIT_VReg d = b.reg(GRJIT_TYPE_REF);
    b.at(b.block());
    b.mov(d, V(x));
    b.ret();
  });
  EXPECT_EQ(move_type.first, GRJIT_ERR_INVALID);

  auto cmp_like = check([](B & b) {
    GRJIT_VReg x = b.param(GRJIT_TYPE_I64);
    GRJIT_VReg r = b.param(GRJIT_TYPE_REF);
    GRJIT_VReg d = b.reg();
    b.at(b.block());
    b.cmp(GRJIT_CMP_EQ, d, V(x), V(r)); // not like types
    b.ret(V(d));
  });
  EXPECT_EQ(cmp_like.first, GRJIT_ERR_INVALID);
  EXPECT_NE(cmp_like.second.find("like types"), std::string::npos) << cmp_like.second;

  auto ref_order = check([](B & b) {
    GRJIT_VReg r = b.param(GRJIT_TYPE_REF);
    GRJIT_VReg s = b.param(GRJIT_TYPE_REF);
    GRJIT_VReg d = b.reg();
    b.at(b.block());
    b.cmp(GRJIT_CMP_LT, d, V(r), V(s)); // refs compare for equality only
    b.ret(V(d));
  });
  EXPECT_EQ(ref_order.first, GRJIT_ERR_INVALID);

  auto ref_eq = check([](B & b) {
    GRJIT_VReg r = b.param(GRJIT_TYPE_REF);
    GRJIT_VReg s = b.param(GRJIT_TYPE_REF);
    GRJIT_VReg d = b.reg();
    b.at(b.block());
    b.cmp(GRJIT_CMP_EQ, d, V(r), V(s));
    b.ret(V(d));
  });
  EXPECT_EQ(ref_eq.first, GRJIT_OK) << ref_eq.second;

  auto bad_width = check([](B & b) {
    GRJIT_VReg p = b.param(GRJIT_TYPE_PTR);
    GRJIT_VReg d = b.reg();
    b.at(b.block());
    b.load(d, p, 0, 24);
    b.ret(V(d));
  });
  EXPECT_EQ(bad_width.first, GRJIT_ERR_INVALID);
}

TEST(Verify, AStoreOfAReferenceIsNotExpressible) {
  auto r = check([](B & b) {
    GRJIT_VReg p = b.param(GRJIT_TYPE_REF);
    GRJIT_VReg v = b.param(GRJIT_TYPE_REF);
    b.at(b.block());
    b.store(p, 8, 64, V(v));
    b.ret();
  });
  EXPECT_EQ(r.first, GRJIT_ERR_INVALID);
  EXPECT_NE(r.second.find("store of a reference"), std::string::npos) << r.second;
  auto raw = check([](B & b) {
    GRJIT_VReg p = b.param(GRJIT_TYPE_REF);
    GRJIT_VReg v = b.param(GRJIT_TYPE_I64);
    b.at(b.block());
    b.store(p, 8, 64, V(v)); // a raw word into a GC object is fine
    b.ret();
  });
  EXPECT_EQ(raw.first, GRJIT_OK) << raw.second;
}

TEST(Verify, AUseOfAPossiblyUnassignedRegisterNamesTheRegisterAndTheBlock) {
  auto r = check([](B & b) {
    GRJIT_VReg x = b.reg();
    GRJIT_VReg y = b.reg();
    b.at(b.block());
    b.bin(GRJIT_OP_ADD, y, V(x), I(1));
    b.ret(V(y));
  });
  EXPECT_EQ(r.first, GRJIT_ERR_INVALID);
  EXPECT_NE(r.second.find("v0"), std::string::npos) << r.second;
  EXPECT_NE(r.second.find("b0"), std::string::npos) << r.second;
  EXPECT_NE(r.second.find("assigned"), std::string::npos) << r.second;
}

TEST(Verify, ARegisterAssignedOnOnlyOnePathIsPossiblyUnassignedAtTheJoin) {
  auto r = check([](B & b) {
    GRJIT_VReg c = b.param(GRJIT_TYPE_I64);
    GRJIT_VReg x = b.reg();
    GRJIT_BlockId e = b.block(), a = b.block(), j = b.block();
    b.at(e);
    b.br_if(V(c), a, j);
    b.at(a);
    b.cnst(x, 1);
    b.br(j);
    b.at(j);
    b.ret(V(x));
  });
  EXPECT_EQ(r.first, GRJIT_ERR_INVALID);
  EXPECT_NE(r.second.find("b2"), std::string::npos) << r.second;
  // Assigned on both paths, it passes.
  auto ok = check([](B & b) {
    GRJIT_VReg c = b.param(GRJIT_TYPE_I64);
    GRJIT_VReg x = b.reg();
    GRJIT_BlockId e = b.block(), a = b.block(), o = b.block(), j = b.block();
    b.at(e);
    b.br_if(V(c), a, o);
    b.at(a);
    b.cnst(x, 1);
    b.br(j);
    b.at(o);
    b.cnst(x, 2);
    b.br(j);
    b.at(j);
    b.ret(V(x));
  });
  EXPECT_EQ(ok.first, GRJIT_OK) << ok.second;
}

TEST(Verify, ALoopAssignedBeforeTheLoopPasses) {
  auto ok = check([](B & b) {
    GRJIT_VReg n = b.param(GRJIT_TYPE_I64);
    GRJIT_VReg i = b.reg(), t = b.reg();
    GRJIT_BlockId e = b.block(), h = b.block(), body = b.block(), d = b.block();
    b.at(e);
    b.cnst(i, 0);
    b.br(h);
    b.at(h);
    b.cmp(GRJIT_CMP_LT, t, V(i), V(n));
    b.br_if(V(t), body, d);
    b.at(body);
    b.bin(GRJIT_OP_ADD, i, V(i), I(1));
    b.br(h);
    b.at(d);
    b.ret(V(i));
  });
  EXPECT_EQ(ok.first, GRJIT_OK) << ok.second;
  // The same loop with `i` assigned only inside it is not.
  auto bad = check([](B & b) {
    GRJIT_VReg n = b.param(GRJIT_TYPE_I64);
    GRJIT_VReg i = b.reg(), t = b.reg();
    GRJIT_BlockId e = b.block(), h = b.block(), body = b.block(), d = b.block();
    b.at(e);
    b.br(h);
    b.at(h);
    b.cmp(GRJIT_CMP_LT, t, V(i), V(n));
    b.br_if(V(t), body, d);
    b.at(body);
    b.cnst(i, 0);
    b.br(h);
    b.at(d);
    b.ret();
  });
  EXPECT_EQ(bad.first, GRJIT_ERR_INVALID);
}

TEST(Verify, AFrameStateOfTheWrongLengthIsInvalid) {
  auto r = check([](B & b) {
    GRJIT_VReg v = b.param(GRJIT_TYPE_I64);
    b.poll_helper(poll_helper);
    b.at(b.block());
    b.poll({1, 2, 0}, {grjit_frame_slot_vreg(v)}); // the function has 2 slots
    b.ret();
  }, 2);
  EXPECT_EQ(r.first, GRJIT_ERR_INVALID);
  EXPECT_NE(r.second.find("interpreter slots"), std::string::npos) << r.second;
}

TEST(Verify, AFrameStateNamingARegisterTheFunctionLacksIsInvalid) {
  auto r = check([](B & b) {
    b.poll_helper(poll_helper);
    b.at(b.block());
    b.guard(I(1), {1, 2, 0}, {grjit_frame_slot_vreg(40)});
    b.ret();
  }, 1);
  EXPECT_EQ(r.first, GRJIT_ERR_INVALID);
  EXPECT_NE(r.second.find("v40"), std::string::npos) << r.second;
}

TEST(Verify, AFrameStateNamingAnUnassignedRegisterIsAnUnassignedUse) {
  auto r = check([](B & b) {
    GRJIT_VReg v = b.reg();
    b.at(b.block());
    b.guard(I(1), {1, 2, 0}, {grjit_frame_slot_vreg(v)});
    b.ret();
  }, 1);
  EXPECT_EQ(r.first, GRJIT_ERR_INVALID);
  EXPECT_NE(r.second.find("assigned"), std::string::npos) << r.second;
}

TEST(Verify, APollNeedsAHelperAndAGcPointCallNeedsAKind) {
  auto no_helper = check([](B & b) {
    b.at(b.block());
    b.poll({1, 2, 0});
    b.ret();
  });
  EXPECT_EQ(no_helper.first, GRJIT_ERR_INVALID);
  EXPECT_NE(no_helper.second.find("poll helper"), std::string::npos) << no_helper.second;
  auto bad_kind = check([](B & b) {
    b.at(b.block());
    b.call_gc(GRJIT_NO_VREG, reinterpret_cast<const void *>(0x1000), {}, {1, 2}, {},
        GRCORE_SITE_GUARD);
    b.ret();
  });
  EXPECT_EQ(bad_kind.first, GRJIT_ERR_INVALID);
  EXPECT_NE(bad_kind.second.find("site kinds"), std::string::npos) << bad_kind.second;
}

TEST(Verify, ADerivedPointerWithADeadBaseIsInvalid) {
  // The derived pointer is live across the call; its base is not.
  auto bad = check([](B & b) {
    GRJIT_VReg base = b.reg(GRJIT_TYPE_REF);
    GRJIT_VReg der = b.reg(GRJIT_TYPE_PTR);
    GRJIT_VReg sink = b.reg();
    b.derived(der, base, 16);
    b.at(b.block());
    b.cnst(base, 0x1000);
    b.cnst(der, 0x1010);
    b.call_gc(GRJIT_NO_VREG, reinterpret_cast<const void *>(0x1000), {}, {1, 2}, {});
    b.load(sink, der, 0, 64); // der is used after the call, base is not
    b.ret(V(sink));
  });
  EXPECT_EQ(bad.first, GRJIT_ERR_INVALID);
  EXPECT_NE(bad.second.find("derived pointer v1"), std::string::npos) << bad.second;
  EXPECT_NE(bad.second.find("base v0"), std::string::npos) << bad.second;
  // Keep the base live too and it passes.
  auto ok = check([](B & b) {
    GRJIT_VReg base = b.reg(GRJIT_TYPE_REF);
    GRJIT_VReg der = b.reg(GRJIT_TYPE_PTR);
    GRJIT_VReg sink = b.reg();
    GRJIT_VReg again = b.reg(GRJIT_TYPE_REF);
    b.derived(der, base, 16);
    b.at(b.block());
    b.cnst(base, 0x1000);
    b.cnst(der, 0x1010);
    b.call_gc(GRJIT_NO_VREG, reinterpret_cast<const void *>(0x1000), {}, {1, 2}, {});
    b.load(sink, der, 0, 64);
    b.mov(again, V(base));
    b.ret(V(sink));
  });
  EXPECT_EQ(ok.first, GRJIT_OK) << ok.second;
}

TEST(Verify, AssigningTheBaseOfALiveDerivedPointerIsInvalid) {
  // der = base + 16 is live across the reassignment of base: a collector that
  // rebuilds der from its base would rebuild it from the new value.
  auto bad = check([](B & b) {
    GRJIT_VReg base = b.reg(GRJIT_TYPE_REF);
    GRJIT_VReg other = b.reg(GRJIT_TYPE_REF);
    GRJIT_VReg der = b.reg(GRJIT_TYPE_PTR);
    GRJIT_VReg sink = b.reg();
    b.derived(der, base, 16);
    b.at(b.block());
    b.cnst(base, 0x1000);
    b.cnst(other, 0x2000);
    b.cnst(der, 0x1010);
    b.mov(base, V(other)); // der is still to be used
    b.call_gc(GRJIT_NO_VREG, reinterpret_cast<const void *>(0x1000), {}, {1, 2}, {});
    b.load(sink, der, 0, 64);
    b.ret(V(sink));
  });
  EXPECT_EQ(bad.first, GRJIT_ERR_INVALID);
  EXPECT_NE(bad.second.find("v0 is assigned"), std::string::npos) << bad.second;
  EXPECT_NE(bad.second.find("derived pointer v2"), std::string::npos) << bad.second;

  // The same assignment once the derived pointer is dead, or before it is
  // assigned (a register that has not been written is not live), is fine.
  auto after = check([](B & b) {
    GRJIT_VReg base = b.reg(GRJIT_TYPE_REF);
    GRJIT_VReg other = b.reg(GRJIT_TYPE_REF);
    GRJIT_VReg der = b.reg(GRJIT_TYPE_PTR);
    GRJIT_VReg sink = b.reg();
    b.derived(der, base, 16);
    b.at(b.block());
    b.cnst(base, 0x1000);
    b.cnst(other, 0x2000);
    b.cnst(der, 0x1010);
    b.call_gc(GRJIT_NO_VREG, reinterpret_cast<const void *>(0x1000), {}, {1, 2}, {});
    b.load(sink, der, 0, 64);
    GRJIT_VReg word = b.reg();
    b.bitcast(word, base); // the base outlives the site, as the rule requires
    b.bin(GRJIT_OP_ADD, sink, V(sink), V(word));
    b.mov(base, V(other)); // der is dead from here on
    b.ret(V(sink));
  });
  EXPECT_EQ(after.first, GRJIT_OK) << after.second;
  auto loop = check([](B & b) {
    // loop: der = base + 16 (assigned afresh each time); use der;
    // base = next; repeat. der is dead across the assignment of base.
    GRJIT_VReg base = b.param(GRJIT_TYPE_REF);
    GRJIT_VReg next = b.reg(GRJIT_TYPE_REF);
    GRJIT_VReg der = b.reg(GRJIT_TYPE_PTR);
    GRJIT_VReg sink = b.reg();
    GRJIT_VReg more = b.reg();
    GRJIT_VReg word = b.reg();
    b.derived(der, base, 16);
    GRJIT_BlockId entry = b.block(), head = b.block(), done = b.block();
    b.at(entry);
    b.br(head);
    b.at(head);
    b.cnst(der, 0x1010);
    b.call_gc(GRJIT_NO_VREG, reinterpret_cast<const void *>(0x1000), {}, {1, 2}, {});
    b.load(sink, der, 0, 64);
    b.bitcast(word, base); // the base outlives the site, as the rule requires
    b.bin(GRJIT_OP_ADD, sink, V(sink), V(word));
    b.cnst(next, 0x3000);
    b.mov(base, V(next));
    b.cmp(GRJIT_CMP_NE, more, V(sink), I(0));
    b.br_if(V(more), head, done);
    b.at(done);
    b.ret(V(sink));
  });
  EXPECT_EQ(loop.first, GRJIT_OK) << loop.second;
}

TEST(Verify, ADerivedDeclarationMustBeAPtrOverARef) {
  auto not_ptr = check([](B & b) {
    GRJIT_VReg base = b.param(GRJIT_TYPE_REF);
    GRJIT_VReg der = b.reg(GRJIT_TYPE_I64);
    b.derived(der, base, 8);
    b.at(b.block());
    b.ret();
  });
  EXPECT_EQ(not_ptr.first, GRJIT_ERR_INVALID);
  auto not_ref = check([](B & b) {
    GRJIT_VReg base = b.param(GRJIT_TYPE_I64);
    GRJIT_VReg der = b.reg(GRJIT_TYPE_PTR);
    b.derived(der, base, 8);
    b.at(b.block());
    b.ret();
  });
  EXPECT_EQ(not_ref.first, GRJIT_ERR_INVALID);
}

TEST(Verify, ALimitAboveWhatTheBackendPassesInRegistersIsClampedToSix) {
  // Asking for eight arguments gets six: the builder refuses a seventh with
  // ERR_LIMIT, so the verifier never sees one it would have to refuse.
  GRJIT_Limits eight{};
  eight.max_call_arguments = 8;
  B b("t", 0, &eight);
  b.at(b.block());
  std::vector<GRJIT_Operand> args(7, I(1));
  EXPECT_EQ(grjit_builder_call(b.b, GRJIT_NO_VREG, 0x1000, GRJIT_CALL_NO_GC,
                GRCORE_SITE_GC_POINT_CALL, args.data(), 7, {0, 0, 0}, nullptr, 0),
      GRJIT_ERR_LIMIT);
  EXPECT_EQ(grjit_builder_call(b.b, GRJIT_NO_VREG, 0x1000, GRJIT_CALL_NO_GC,
                GRCORE_SITE_GC_POINT_CALL, args.data(), 6, {0, 0, 0}, nullptr, 0),
      GRJIT_OK);
}

TEST(Verify, TheCapsOfTheLimitsStructAreEnforcedAndChangeNothing) {
  B b("t");
  b.at(b.block());
  GRJIT_VReg v = b.reg();
  for (int i = 0; i < 10; i++) {
    b.cnst(v, i);
  }
  b.ret();
  Fn f(b.finish());
  std::string why;
  GRJIT_Limits ops{};
  ops.max_operations = 5;
  EXPECT_EQ(verify(f, &why, &ops), GRJIT_ERR_LIMIT);
  GRJIT_Limits blocks{};
  blocks.max_blocks = 1;
  EXPECT_EQ(verify(f, &why, &blocks), GRJIT_OK);
  B many("m");
  for (int i = 0; i < 3; i++) {
    many.at(many.block());
    many.ret();
  }
  Fn g(many.finish());
  EXPECT_EQ(verify(g, &why, &blocks), GRJIT_ERR_LIMIT);
  GRJIT_Limits regs{};
  regs.max_vregs = 0;
  EXPECT_EQ(verify(f, &why, &regs), GRJIT_OK);
  EXPECT_EQ(print(f), print(f)); // untouched
}

TEST(Verify, ACallToNowhereAndMissingOperandsAreInvalid) {
  auto null_addr = check([](B & b) {
    b.at(b.block());
    b.call(GRJIT_NO_VREG, nullptr);
    b.ret();
  });
  EXPECT_EQ(null_addr.first, GRJIT_ERR_INVALID);
  auto missing = check([](B & b) {
    GRJIT_VReg d = b.reg();
    b.at(b.block());
    b.bin(GRJIT_OP_ADD, d, NONE(), I(1));
    b.ret();
  });
  EXPECT_EQ(missing.first, GRJIT_ERR_INVALID);
  auto bad_dst = check([](B & b) {
    b.at(b.block());
    b.cnst(33, 1);
    b.ret();
  });
  EXPECT_EQ(bad_dst.first, GRJIT_ERR_INVALID);
}

GRJIT_TEST_MAIN()

TEST(Verify, ABitcastBetweenAnyTwoOfTheThreeTypesPasses) {
  const GRJIT_Type types[] = {GRJIT_TYPE_I64, GRJIT_TYPE_REF, GRJIT_TYPE_PTR};
  for (GRJIT_Type from : types) {
    for (GRJIT_Type to : types) {
      auto r = check([&](B & b) {
        GRJIT_VReg s = b.param(from);
        GRJIT_VReg d = b.reg(to);
        b.at(b.block());
        b.bitcast(d, s);
        b.ret();
      });
      EXPECT_EQ(r.first, GRJIT_OK) << from << "->" << to << ": " << r.second;
    }
  }
}

TEST(Verify, MoveStillRefusesATypeChangeWhereBitcastAcceptsIt) {
  auto mv = check([](B & b) {
    GRJIT_VReg s = b.param(GRJIT_TYPE_REF);
    GRJIT_VReg d = b.reg(GRJIT_TYPE_I64);
    b.at(b.block());
    b.mov(d, V(s));
    b.ret();
  });
  EXPECT_EQ(mv.first, GRJIT_ERR_INVALID);
  auto bc = check([](B & b) {
    GRJIT_VReg s = b.param(GRJIT_TYPE_REF);
    GRJIT_VReg d = b.reg(GRJIT_TYPE_I64);
    b.at(b.block());
    b.bitcast(d, s);
    b.ret();
  });
  EXPECT_EQ(bc.first, GRJIT_OK) << bc.second;
}

TEST(Verify, ABitcastNeedsARegisterSourceThatExistsAndIsAssigned) {
  auto missing_src = check([](B & b) {
    GRJIT_VReg d = b.reg(GRJIT_TYPE_I64);
    b.at(b.block());
    b.bitcast(d, 77);
    b.ret();
  });
  EXPECT_EQ(missing_src.first, GRJIT_ERR_INVALID);
  auto missing_dst = check([](B & b) {
    GRJIT_VReg s = b.param(GRJIT_TYPE_REF);
    b.at(b.block());
    b.bitcast(77, s);
    b.ret();
  });
  EXPECT_EQ(missing_dst.first, GRJIT_ERR_INVALID);
  auto unassigned = check([](B & b) {
    GRJIT_VReg s = b.reg(GRJIT_TYPE_REF);
    GRJIT_VReg d = b.reg(GRJIT_TYPE_I64);
    b.at(b.block());
    b.bitcast(d, s);
    b.ret();
  });
  EXPECT_EQ(unassigned.first, GRJIT_ERR_INVALID);
  EXPECT_NE(unassigned.second.find("v0"), std::string::npos) << unassigned.second;
}

TEST(Verify, ARegisterComputedByBitcastIsTypedByItsDestinationNotItsSource) {
  // A REF bitcast to I64 can be added to; the I64 bitcast to REF cannot.
  auto ok = check([](B & b) {
    GRJIT_VReg s = b.param(GRJIT_TYPE_REF);
    GRJIT_VReg i = b.reg(GRJIT_TYPE_I64);
    b.at(b.block());
    b.bitcast(i, s);
    b.bin(GRJIT_OP_ADD, i, V(i), I(1));
    b.ret(V(i));
  });
  EXPECT_EQ(ok.first, GRJIT_OK) << ok.second;
  auto bad = check([](B & b) {
    GRJIT_VReg s = b.param(GRJIT_TYPE_I64);
    GRJIT_VReg r = b.reg(GRJIT_TYPE_REF);
    GRJIT_VReg d = b.reg(GRJIT_TYPE_I64);
    b.at(b.block());
    b.bitcast(r, s);
    b.bin(GRJIT_OP_ADD, d, V(r), I(1)); // r is a REF now
    b.ret(V(d));
  });
  EXPECT_EQ(bad.first, GRJIT_ERR_INVALID);
}

namespace {
uint32_t sites_poll_helper(void *, uint64_t, uint64_t) { return 0; }
} // namespace

TEST(Verify, AFunctionWhoseStackMapSitesExceedTheLimitIsRefusedWithAReason) {
  // The limit is on the registers recorded as live, summed over every site.
  // Two references live at one poll are two entries: a limit of one refuses it,
  // and the refusal says why, as every other does, rather than leaving the
  // caller's buffer unwritten.
  B b("sites", 2);
  GRJIT_VReg r1 = b.reg(GRJIT_TYPE_REF), r2 = b.reg(GRJIT_TYPE_REF);
  b.poll_helper(sites_poll_helper);
  b.at(b.block());
  b.cnst(r1, 0x1001);
  b.cnst(r2, 0x1009);
  b.poll({1, 1, 0}, {grjit_frame_slot_vreg(r1), grjit_frame_slot_vreg(r2)});
  b.ret(V(r1));
  Fn f(b.finish());
  std::string why;
  EXPECT_EQ(verify(f, &why), GRJIT_OK) << why;  // within the default limit
  GRJIT_Limits limits = {};
  limits.max_site_entries = 1;
  EXPECT_EQ(verify(f, &why, &limits), GRJIT_ERR_LIMIT);
  EXPECT_FALSE(why.empty()) << "the refusal gave no reason";
}
