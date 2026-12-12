package org.contatg.carsrecomp.carsprobe;
public final class FrameGateTest {
    public static void main(String[] args){
        long normal=33333333L,fast=16666667L;
        if(!FrameGate.allow(normal,normal,60)||
           !FrameGate.allow(40000000L,40000000L,60)||
           FrameGate.allow(4500000000L,4500000000L,60)||
           FrameGate.allow(fast,fast,60)||
           FrameGate.allow(normal,0,60)||
           FrameGate.allow(normal,fast,120)||
           FrameGate.allow(50000000L,50000000L,120)||
           !FrameGate.allow(fast,fast,120))throw new AssertionError();
        System.out.println("FrameGate 8/8");
    }
}
