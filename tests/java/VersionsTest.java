package org.quakec.engine;

public class VersionsTest {
    private static void older(String a, String b) {
        if (Versions.compare(a, b) >= 0 || Versions.compare(b, a) <= 0 || Versions.compare(a, a) != 0)
            throw new AssertionError(a + " should be older than " + b);
    }

    public static void main(String[] args) {
        older("0.1.0", "0.2.0");
        older("v0.9.0", "0.10.0");
        older("0.1.0-alpha", "0.1.0");
        older("0.1.0-alpha", "0.1.0-beta");
        older("0.1.0", "0.1.1-alpha");
        System.out.println("version order: ok");
    }
}
