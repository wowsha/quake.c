package org.quakec.engine;

/** Orders release tags the way the desktop updater does (src/update.c). */
final class Versions {
    /** "v1.2.3-beta" style: numbers first; a suffix comes before the plain version. */
    static int compare(String a, String b) {
        a = a.startsWith("v") ? a.substring(1) : a;
        b = b.startsWith("v") ? b.substring(1) : b;
        int i = 0, j = 0;
        for (int part = 0; part < 3; part++) {
            long x = 0, y = 0;
            while (i < a.length() && Character.isDigit(a.charAt(i))) x = x * 10 + a.charAt(i++) - '0';
            while (j < b.length() && Character.isDigit(b.charAt(j))) y = y * 10 + b.charAt(j++) - '0';
            if (x != y) return x < y ? -1 : 1;
            if (i < a.length() && a.charAt(i) == '.') i++;
            if (j < b.length() && b.charAt(j) == '.') j++;
        }
        String s = a.substring(i), t = b.substring(j);
        if (s.isEmpty() || t.isEmpty()) return s.isEmpty() == t.isEmpty() ? 0 : s.isEmpty() ? 1 : -1;
        return Integer.signum(s.compareTo(t));
    }
}
