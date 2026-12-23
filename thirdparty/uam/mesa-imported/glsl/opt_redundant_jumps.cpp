/*
 * Copyright © 2010 Intel Corporation
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */

/**
 * \file opt_redundant_jumps.cpp
 * Remove certain types of redundant jumps
 */

#include "ir.h"
#include "ir_optimization.h"

namespace {

class redundant_jumps_visitor : public ir_hierarchical_visitor {
public:
   redundant_jumps_visitor()
   {
      this->progress = false;
   }

   virtual ir_visitor_status visit_leave(ir_if *);
   virtual ir_visitor_status visit_leave(ir_loop *);
   virtual ir_visitor_status visit_enter(ir_assignment *);

   bool progress;
};

} /* unnamed namespace */

/* FH1-nx (uam patch 20): a switch or a do-while(false) reaches here as a loop that always leaves in its first pass. Its
 * constants never went in (a loop may come back) and its breaks cost a PBK, a PCNT and a BRK each.
 * The code after an `if` whose arm breaks runs in the other arm only: moved there, no break is needed and the loop is
 * its body. The same threads run the same instructions in the same order.
 */
static bool
has_jump(exec_list *list, bool only_continue)
{
   foreach_in_list(ir_instruction, node, list) {
      if (node->ir_type == ir_type_loop_jump) {
         if (!only_continue || ((ir_loop_jump *) node)->mode == ir_loop_jump::jump_continue)
            return true;
      } else if (ir_if *branch = node->as_if()) {
         if (has_jump(&branch->then_instructions, only_continue) || has_jump(&branch->else_instructions, only_continue))
            return true;
      }
   }
   return false;
}

static bool
falls_through(exec_list *list)
{
   foreach_in_list(ir_instruction, node, list) {
      if (node->ir_type == ir_type_loop_jump)
         return false;
      ir_if *branch = node->as_if();
      if (branch && !falls_through(&branch->then_instructions) && !falls_through(&branch->else_instructions))
         return false;
   }
   return true;
}

bool
loop_runs_once(ir_loop *ir)
{
   return !has_jump(&ir->body_instructions, true) && !falls_through(&ir->body_instructions);
}

/* more_after: code of an outer list still runs after this one. The depth limit keeps the branch stack of a long switch
 * within what the hardware holds without memory. */
static bool
can_drop_breaks(exec_list *list, bool more_after, unsigned depth)
{
   foreach_in_list(ir_instruction, node, list) {
      if (node->ir_type == ir_type_loop_jump)
         return true;
      ir_if *branch = node->as_if();
      if (!branch || (!has_jump(&branch->then_instructions, false) && !has_jump(&branch->else_instructions, false)))
         continue;
      const bool rest = more_after || !node->get_next()->is_tail_sentinel();
      const bool then_falls = falls_through(&branch->then_instructions);
      const bool else_falls = falls_through(&branch->else_instructions);
      if ((rest && then_falls && else_falls) || depth >= 4 ||
          !can_drop_breaks(&branch->then_instructions, rest && then_falls, depth + 1) ||
          !can_drop_breaks(&branch->else_instructions, rest && else_falls, depth + 1))
         return false;
      if (!then_falls && !else_falls)
         return true;
      ++depth; /* what follows moves into the arm */
   }
   return true;
}

static void
drop_breaks(exec_list *list)
{
   foreach_in_list_safe(ir_instruction, node, list) {
      ir_if *branch = node->as_if();
      const bool jump = node->ir_type == ir_type_loop_jump;
      if (!jump && (!branch || (!has_jump(&branch->then_instructions, false) &&
                                !has_jump(&branch->else_instructions, false))))
         continue;
      exec_list *arm = !branch ? NULL : falls_through(&branch->then_instructions) ? &branch->then_instructions :
                       falls_through(&branch->else_instructions) ? &branch->else_instructions : NULL;
      while (!node->get_next()->is_tail_sentinel()) {
         exec_node *rest = node->get_next();
         rest->remove();
         if (arm)
            arm->push_tail(rest);
      }
      if (jump) {
         node->remove();
      } else {
         drop_breaks(&branch->then_instructions);
         drop_breaks(&branch->else_instructions);
      }
      return;
   }
}

/* We only care about the top level instructions, so don't descend
 * into expressions.
 */
ir_visitor_status
redundant_jumps_visitor::visit_enter(ir_assignment *)
{
   return visit_continue_with_parent;
}

ir_visitor_status
redundant_jumps_visitor::visit_leave(ir_if *ir)
{
   /* If the last instruction in both branches is a 'break' or a 'continue',
    * pull it out of the branches and insert it after the if-statment.  Note
    * that both must be the same type (either 'break' or 'continue').
    */
   ir_instruction *const last_then =
      (ir_instruction *) ir->then_instructions.get_tail();
   ir_instruction *const last_else =
      (ir_instruction *) ir->else_instructions.get_tail();

   if ((last_then == NULL) || (last_else == NULL))
      return visit_continue;

   if ((last_then->ir_type != ir_type_loop_jump)
       || (last_else->ir_type != ir_type_loop_jump))
      return visit_continue;

   ir_loop_jump *const then_jump = (ir_loop_jump *) last_then;
   ir_loop_jump *const else_jump = (ir_loop_jump *) last_else;

   if (then_jump->mode != else_jump->mode)
      return visit_continue;

   then_jump->remove();
   else_jump->remove();
   this->progress = true;

   ir->insert_after(then_jump);

   /* If both branchs of the if-statement are now empty, remove the
    * if-statement.
    */
   if (ir->then_instructions.is_empty() && ir->else_instructions.is_empty())
      ir->remove();

   return visit_continue;
}


ir_visitor_status
redundant_jumps_visitor::visit_leave(ir_loop *ir)
{
   if (loop_runs_once(ir) && can_drop_breaks(&ir->body_instructions, false, 0)) {
      drop_breaks(&ir->body_instructions);
      ir->insert_before(&ir->body_instructions);
      ir->remove();
      this->progress = true;
      return visit_continue;
   }

   /* If the last instruction of a loop body is a 'continue', remove it.
    */
   ir_instruction *const last =
      (ir_instruction *) ir->body_instructions.get_tail();

   if (last && (last->ir_type == ir_type_loop_jump)
       && (((ir_loop_jump *) last)->mode == ir_loop_jump::jump_continue)) {
      last->remove();
      this->progress = true;
   }

   return visit_continue;
}


bool
optimize_redundant_jumps(exec_list *instructions)
{
   redundant_jumps_visitor v;

   v.run(instructions);
   return v.progress;
}
