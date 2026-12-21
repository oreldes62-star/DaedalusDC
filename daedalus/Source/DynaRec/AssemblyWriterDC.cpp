/*
Copyright (C) 2005 StrmnNrmn

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/

#include "stdafx.h"
#include "AssemblyWriterDC.h"

#include "Core/Registers.h"

#include "OSHLE/ultra_R4300.h"

#include <limits.h>

//*****************************************************************************
//	Get the opcodes for loading a 32 bit constant into the specified
//	register. If this can be performed in a single op, the second opcode is NOP.
//	This is useful for splitting a constant load and using the branch delay slot.
//*****************************************************************************
void	CAssemblyWriterDC::GetLoadConstantOps( EPspReg reg, s32 value, DCOpCode * p_op1, DCOpCode * p_op2 )
{
	DCOpCode	op1;
	DCOpCode	op2;

	if ( value >= SHRT_MIN && value <= SHRT_MAX )
	{
		// ORI
		op1.op = OP_ADDIU;
		op1.rt = reg;
		op1.rs = PspReg_R0;
		op1.immediate = u16( value );

		// NOP
		op2._u32 = 0;
	}
	else
	{
		// It's too large - we need to load in two parts
		op1.op = OP_LUI;
		op1.rt = reg;
		op1.rs = PspReg_R0;
		op1.immediate = u16( value >> 16 );

		if ( u16( value ) != 0 )
		{
			op2.op = OP_ORI;
			op2.rt = reg;
			op2.rs = reg;
			op2.immediate = u16( value );
		}
		else
		{
			// NOP
			op2._u32 = 0;
		}
	}

	*p_op1 = op1;
	*p_op2 = op2;
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::LoadConstant( EPspReg reg, s32 value )
{
	DCOpCode	op1;
	DCOpCode	op2;

	GetLoadConstantOps( reg, value, &op1, &op2 );

	AppendOp( op1 );

	// There may not be a second op if the low bits are 0, or the constant is small
	if( op2._u32 != 0 )
	{
		AppendOp( op2 );
	}
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::LoadRegister( EPspReg reg_dst, OpCodeValue load_op, EPspReg reg_base, s16 offset )
{
	DCOpCode		op_code;
	op_code._u32 = 0;

	op_code.op = load_op;
	op_code.rt = reg_dst;
	op_code.base = reg_base;
	op_code.immediate = offset;

	AppendOp( op_code );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::StoreRegister( EPspReg reg_src, OpCodeValue store_op, EPspReg reg_base, s16 offset )
{
	DCOpCode		op_code;
	op_code._u32 = 0;

	op_code.op = store_op;
	op_code.rt = reg_src;
	op_code.base = reg_base;
	op_code.immediate = offset;

	AppendOp( op_code );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::NOP()
{
	DCOpCode		op_code;
	op_code._u32 = 0;
	AppendOp( op_code );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::SW( EPspReg reg_src, EPspReg reg_base, s16 offset )
{
	StoreRegister( reg_src, OP_SW, reg_base, offset );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::SH( EPspReg reg_src, EPspReg reg_base, s16 offset )
{
	StoreRegister( reg_src, OP_SH, reg_base, offset );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::SB( EPspReg reg_src, EPspReg reg_base, s16 offset )
{
	StoreRegister( reg_src, OP_SB, reg_base, offset );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::LB( EPspReg reg_dst, EPspReg reg_base, s16 offset )
{
	LoadRegister( reg_dst, OP_LB, reg_base, offset );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::LBU( EPspReg reg_dst, EPspReg reg_base, s16 offset )
{
	LoadRegister( reg_dst, OP_LBU, reg_base, offset );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::LH( EPspReg reg_dst, EPspReg reg_base, s16 offset )
{
	LoadRegister( reg_dst, OP_LH, reg_base, offset );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::LHU( EPspReg reg_dst, EPspReg reg_base, s16 offset )
{
	LoadRegister( reg_dst, OP_LHU, reg_base, offset );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::LW( EPspReg reg_dst, EPspReg reg_base, s16 offset )
{
	LoadRegister( reg_dst, OP_LW, reg_base, offset );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::LWC1( EPspFloatReg reg_dst, EPspReg reg_base, s16 offset )
{
	DCOpCode		op_code;
	op_code._u32 = 0;

	op_code.op = OP_LWC1;
	op_code.ft = reg_dst;
	op_code.base = reg_base;
	op_code.immediate = offset;

	AppendOp( op_code );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::SWC1( EPspFloatReg reg_src, EPspReg reg_base, s16 offset )
{
	DCOpCode		op_code;
	op_code._u32 = 0;

	op_code.op = OP_SWC1;
	op_code.ft = reg_src;
	op_code.base = reg_base;
	op_code.immediate = offset;
	AppendOp( op_code );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::LUI( EPspReg reg, u16 value )
{
	DCOpCode	op_code;
	op_code.op = OP_LUI;
	op_code.rt = reg;
	op_code.rs = PspReg_R0;
	op_code.immediate = value;
	AppendOp( op_code );
}

//*****************************************************************************
//
//*****************************************************************************
CJumpLocation	CAssemblyWriterDC::JAL( CCodeLabel target, bool insert_delay )
{
	CJumpLocation	jump_location( mpAssemblyBuffer->GetJumpLocation() );

	DCOpCode	op_code;
	op_code._u32 = 0;
	op_code.op = OP_JAL;
	op_code.target = target.GetTargetU32() >> 2;
	AppendOp( op_code );

	if(insert_delay)
	{
		// Stuff a nop in the delay slot
		op_code._u32 = 0;
		AppendOp( op_code );
	}

	return jump_location;
}

//*****************************************************************************
//
//*****************************************************************************
CJumpLocation	CAssemblyWriterDC::J( CCodeLabel target, bool insert_delay )
{
	CJumpLocation	jump_location( mpAssemblyBuffer->GetJumpLocation() );

	DCOpCode	op_code;
	op_code._u32 = 0;
	op_code.op = OP_J;
	op_code.target = target.GetTargetU32() >> 2;
	AppendOp( op_code );

	if(insert_delay)
	{
		// Stuff a nop in the delay slot
		op_code._u32 = 0;
		AppendOp( op_code );
	}

	return jump_location;
}

//*****************************************************************************
//
//*****************************************************************************
void 	CAssemblyWriterDC::JR( EPspReg reg_link, bool insert_delay )
{
	DCOpCode	op_code;
	op_code._u32 = 0;
	op_code.op = OP_SPECOP;
	op_code.spec_op = SpecOp_JR;
	op_code.rs = reg_link;
	AppendOp( op_code );

	if(insert_delay)
	{
		// Stuff a nop in the delay slot
		op_code._u32 = 0;
		AppendOp( op_code );
	}
}

//*****************************************************************************
//
//*****************************************************************************
CJumpLocation	CAssemblyWriterDC::BranchOp( EPspReg a, OpCodeValue op, EPspReg b, CCodeLabel target, bool insert_delay )
{
	CJumpLocation	branch_location( mpAssemblyBuffer->GetJumpLocation() );
	s32				offset( branch_location.GetOffset( target ) );

	DCOpCode	op_code;
	op_code._u32 = 0;
	op_code.op = op;
	op_code.rs = a;
	op_code.rt = b;
	op_code.offset = s16((offset - 4) >> 2);	// Adjust for incremented PC and ignore lower bits
	AppendOp( op_code );

	if(insert_delay)
	{
		// Stuff a nop in the delay slot
		op_code._u32 = 0;
		AppendOp( op_code );
	}

	return branch_location;
}

//*****************************************************************************
//
//*****************************************************************************
CJumpLocation	CAssemblyWriterDC::BNE( EPspReg a, EPspReg b, CCodeLabel target, bool insert_delay )
{
	return BranchOp( a, OP_BNE, b, target, insert_delay );
}

//*****************************************************************************
//
//*****************************************************************************
CJumpLocation	CAssemblyWriterDC::BEQ( EPspReg a, EPspReg b, CCodeLabel target, bool insert_delay )
{
	return BranchOp( a, OP_BEQ, b, target, insert_delay );
}

//*****************************************************************************
//
//*****************************************************************************
CJumpLocation	CAssemblyWriterDC::BLEZ( EPspReg a, CCodeLabel target, bool insert_delay )
{
	return BranchOp( a, OP_BLEZ, PspReg_R0, target, insert_delay );
}

//*****************************************************************************
//
//*****************************************************************************
CJumpLocation	CAssemblyWriterDC::BGTZ( EPspReg a, CCodeLabel target, bool insert_delay )
{
	return BranchOp( a, OP_BGTZ, PspReg_R0, target, insert_delay );
}

//*****************************************************************************
//
//*****************************************************************************
CJumpLocation	CAssemblyWriterDC::BranchRegImmOp( EPspReg a, ERegImmOp op, CCodeLabel target, bool insert_delay )
{
	CJumpLocation	branch_location( mpAssemblyBuffer->GetJumpLocation() );
	s32				offset( branch_location.GetOffset( target ) );

	DCOpCode	op_code;
	op_code._u32 = 0;
	op_code.op = OP_REGIMM;
	op_code.rs = a;
	op_code.regimm_op = op;
	op_code.offset = s16((offset - 4) >> 2);	// Adjust for incremented PC and ignore lower bits
	AppendOp( op_code );

	if(insert_delay)
	{
		// Stuff a nop in the delay slot
		op_code._u32 = 0;
		AppendOp( op_code );
	}

	return branch_location;
}

//*****************************************************************************
//
//*****************************************************************************
CJumpLocation	CAssemblyWriterDC::BLTZ( EPspReg a, CCodeLabel target, bool insert_delay )
{
	return BranchRegImmOp( a, RegImmOp_BLTZ, target, insert_delay );
}

//*****************************************************************************
//
//*****************************************************************************
CJumpLocation	CAssemblyWriterDC::BGEZ( EPspReg a, CCodeLabel target, bool insert_delay )
{
	return BranchRegImmOp( a, RegImmOp_BGEZ, target, insert_delay );
}

//*****************************************************************************
//
//*****************************************************************************
CJumpLocation	CAssemblyWriterDC::BLTZL( EPspReg a, CCodeLabel target, bool insert_delay )
{
	return BranchRegImmOp( a, RegImmOp_BLTZL, target, insert_delay );
}

//*****************************************************************************
//
//*****************************************************************************
CJumpLocation	CAssemblyWriterDC::BGEZL( EPspReg a, CCodeLabel target, bool insert_delay )
{
	return BranchRegImmOp( a, RegImmOp_BGEZL, target, insert_delay );
}


//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::ADDI( EPspReg reg_dst, EPspReg reg_src, s16 value )
{
	DCOpCode	op_code;
	op_code._u32 = 0;
	op_code.op = OP_ADDI;
	op_code.rt = reg_dst;
	op_code.rs = reg_src;
	op_code.immediate = value;
	AppendOp( op_code );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::ADDIU( EPspReg reg_dst, EPspReg reg_src, s16 value )
{
	DCOpCode	op_code;
	op_code._u32 = 0;
	op_code.op = OP_ADDIU;
	op_code.rt = reg_dst;
	op_code.rs = reg_src;
	op_code.immediate = value;
	AppendOp( op_code );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::SLTI( EPspReg reg_dst, EPspReg reg_src, s16 value )
{
	DCOpCode	op_code;
	op_code._u32 = 0;
	op_code.op = OP_SLTI;
	op_code.rt = reg_dst;
	op_code.rs = reg_src;
	op_code.immediate = value;
	AppendOp( op_code );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::SLTIU( EPspReg reg_dst, EPspReg reg_src, s16 value )
{
	DCOpCode	op_code;
	op_code._u32 = 0;
	op_code.op = OP_SLTIU;
	op_code.rt = reg_dst;
	op_code.rs = reg_src;
	op_code.immediate = value;
	AppendOp( op_code );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::ANDI( EPspReg reg_dst, EPspReg reg_src, u16 immediate )
{
	DCOpCode	op_code;
	op_code._u32 = 0;
	op_code.op = OP_ANDI;
	op_code.rt = reg_dst;
	op_code.rs = reg_src;
	op_code.immediate = immediate;
	AppendOp( op_code );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::ORI( EPspReg reg_dst, EPspReg reg_src, u16 immediate )
{
	DCOpCode	op_code;
	op_code._u32 = 0;
	op_code.op = OP_ORI;
	op_code.rt = reg_dst;
	op_code.rs = reg_src;
	op_code.immediate = immediate;
	AppendOp( op_code );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::XORI( EPspReg reg_dst, EPspReg reg_src, u16 immediate )
{
	DCOpCode	op_code;
	op_code._u32 = 0;
	op_code.op = OP_XORI;
	op_code.rt = reg_dst;
	op_code.rs = reg_src;
	op_code.immediate = immediate;
	AppendOp( op_code );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::SLL( EPspReg reg_dst, EPspReg reg_src, u32 shift )
{
	DCOpCode	op_code;
	op_code._u32 = 0;
	op_code.op = OP_SPECOP;
	op_code.rd = reg_dst;
	op_code.rt = reg_src;
	op_code.sa = shift;
	op_code.spec_op = SpecOp_SLL;
	AppendOp( op_code );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::SRL( EPspReg reg_dst, EPspReg reg_src, u32 shift )
{
	DCOpCode	op_code;
	op_code._u32 = 0;
	op_code.op = OP_SPECOP;
	op_code.rd = reg_dst;
	op_code.rt = reg_src;
	op_code.sa = shift;
	op_code.spec_op = SpecOp_SRL;
	AppendOp( op_code );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::SRA( EPspReg reg_dst, EPspReg reg_src, u32 shift )
{
	DCOpCode	op_code;
	op_code._u32 = 0;
	op_code.op = OP_SPECOP;
	op_code.rd = reg_dst;
	op_code.rt = reg_src;
	op_code.sa = shift;
	op_code.spec_op = SpecOp_SRA;
	AppendOp( op_code );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::SpecOpLogical( EPspReg rd, EPspReg rs, ESpecOp op, EPspReg rt )
{
	DCOpCode	op_code;
	op_code._u32 = 0;
	op_code.op = OP_SPECOP;
	op_code.rd = rd;
	op_code.rs = rs;
	op_code.rt = rt;
	op_code.spec_op = op;
	AppendOp( op_code );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::SLLV( EPspReg rd, EPspReg rs, EPspReg rt )
{
	SpecOpLogical( rd, rs, SpecOp_SLLV, rt );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::SRLV( EPspReg rd, EPspReg rs, EPspReg rt )
{
	SpecOpLogical( rd, rs, SpecOp_SRLV, rt );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::SRAV( EPspReg rd, EPspReg rs, EPspReg rt )
{
	SpecOpLogical( rd, rs, SpecOp_SRAV, rt );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::MFLO( EPspReg rd )
{
	SpecOpLogical( rd, PspReg_R0, SpecOp_MFLO, PspReg_R0 );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::MFHI( EPspReg rd )
{
	SpecOpLogical( rd, PspReg_R0, SpecOp_MFHI, PspReg_R0 );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::MULT( EPspReg rs, EPspReg rt )
{
	SpecOpLogical( PspReg_R0, rs, SpecOp_MULT, rt );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::MULTU( EPspReg rs, EPspReg rt )
{
	SpecOpLogical( PspReg_R0, rs, SpecOp_MULTU, rt );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::DIV( EPspReg rs, EPspReg rt )
{
	SpecOpLogical( PspReg_R0, rs, SpecOp_DIV, rt );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::DIVU( EPspReg rs, EPspReg rt )
{
	SpecOpLogical( PspReg_R0, rs, SpecOp_DIVU, rt );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::ADD( EPspReg rd, EPspReg rs, EPspReg rt )
{
	SpecOpLogical( rd, rs, SpecOp_ADD, rt );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::ADDU( EPspReg rd, EPspReg rs, EPspReg rt )
{
	SpecOpLogical( rd, rs, SpecOp_ADDU, rt );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::SUB( EPspReg rd, EPspReg rs, EPspReg rt )
{
	SpecOpLogical( rd, rs, SpecOp_SUB, rt );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::SUBU( EPspReg rd, EPspReg rs, EPspReg rt )
{
	SpecOpLogical( rd, rs, SpecOp_SUBU, rt );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::AND( EPspReg rd, EPspReg rs, EPspReg rt )
{
	SpecOpLogical( rd, rs, SpecOp_AND, rt );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::OR( EPspReg rd, EPspReg rs, EPspReg rt )
{
	SpecOpLogical( rd, rs, SpecOp_OR, rt );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::XOR( EPspReg rd, EPspReg rs, EPspReg rt )
{
	SpecOpLogical( rd, rs, SpecOp_XOR, rt );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::NOR( EPspReg rd, EPspReg rs, EPspReg rt )
{
	SpecOpLogical( rd, rs, SpecOp_NOR, rt );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::SLT( EPspReg rd, EPspReg rs, EPspReg rt )
{
	SpecOpLogical( rd, rs, SpecOp_SLT, rt );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::SLTU( EPspReg rd, EPspReg rs, EPspReg rt )
{
	SpecOpLogical( rd, rs, SpecOp_SLTU, rt );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::Cop1Op( ECop1Op cop1_op, EPspFloatReg fd, EPspFloatReg fs, ECop1OpFunction cop1_funct, EPspFloatReg ft )
{
	DCOpCode	op_code;
	op_code._u32 = 0;
	op_code.op = OP_COPRO1;
	op_code.fd = fd;
	op_code.fs = fs;
	op_code.ft = ft;
	op_code.cop1_op = cop1_op;
	op_code.cop1_funct = cop1_funct;
	AppendOp( op_code );
}

//*****************************************************************************
//	Unary
//*****************************************************************************
void	CAssemblyWriterDC::Cop1Op( ECop1Op cop1_op, EPspFloatReg fd, EPspFloatReg fs, ECop1OpFunction cop1_funct )
{
	DCOpCode	op_code;
	op_code._u32 = 0;
	op_code.op = OP_COPRO1;
	op_code.fd = fd;
	op_code.fs = fs;
	op_code.cop1_op = cop1_op;
	op_code.cop1_funct = cop1_funct;
	AppendOp( op_code );
}


//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::MFC1( EPspReg rt, EPspFloatReg fs )
{
	DCOpCode	op_code;
	op_code._u32 = 0;
	op_code.op = OP_COPRO1;
	op_code.rt = rt;
	op_code.fs = fs;
	op_code.cop1_op = Cop1Op_MFC1;
	AppendOp( op_code );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::MTC1( EPspFloatReg fs, EPspReg rt )
{
	DCOpCode	op_code;
	op_code._u32 = 0;
	op_code.op = OP_COPRO1;
	op_code.rt = rt;
	op_code.fs = fs;
	op_code.cop1_op = Cop1Op_MTC1;
	AppendOp( op_code );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::ADD_S( EPspFloatReg fd, EPspFloatReg fs, EPspFloatReg ft )
{
	Cop1Op( Cop1Op_SInstr, fd, fs, Cop1OpFunc_ADD, ft );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::SUB_S( EPspFloatReg fd, EPspFloatReg fs, EPspFloatReg ft )
{
	Cop1Op( Cop1Op_SInstr, fd, fs, Cop1OpFunc_SUB, ft );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::MUL_S( EPspFloatReg fd, EPspFloatReg fs, EPspFloatReg ft )
{
	Cop1Op( Cop1Op_SInstr, fd, fs, Cop1OpFunc_MUL, ft );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::DIV_S( EPspFloatReg fd, EPspFloatReg fs, EPspFloatReg ft )
{
	Cop1Op( Cop1Op_SInstr, fd, fs, Cop1OpFunc_DIV, ft );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::SQRT_S( EPspFloatReg fd, EPspFloatReg fs )
{
	Cop1Op( Cop1Op_SInstr, fd, fs, Cop1OpFunc_SQRT );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::ABS_S( EPspFloatReg fd, EPspFloatReg fs )
{
	Cop1Op( Cop1Op_SInstr, fd, fs, Cop1OpFunc_ABS );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::MOV_S( EPspFloatReg fd, EPspFloatReg fs )
{
	Cop1Op( Cop1Op_SInstr, fd, fs, Cop1OpFunc_MOV );
}

//*****************************************************************************
//
//*****************************************************************************
void	CAssemblyWriterDC::NEG_S( EPspFloatReg fd, EPspFloatReg fs )
{
	Cop1Op( Cop1Op_SInstr, fd, fs, Cop1OpFunc_NEG );
}
