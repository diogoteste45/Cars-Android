package org.contatg.carsrecomp;

/** Testa o driver padrão em um processo sem os hooks do Turnip. */
public final class SystemRenderer extends MainActivity {
    @Override protected int selectedRenderer() {
        return 2;
    }
}
