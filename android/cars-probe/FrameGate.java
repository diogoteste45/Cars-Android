package org.contatg.carsrecomp.carsprobe;
final class FrameGate {
    // Require two stable real intervals, at least 24 fps, and enough
    // display refresh headroom for a complete second scanout.
    static boolean allow(long ns,long prior,int refresh){
        if(refresh<48||ns<=0||ns>41666667L||prior<=0||prior>41666667L)return false;
        return ns*refresh>=1930000000L&&Math.abs(prior-ns)<=ns/5;
    }
}
