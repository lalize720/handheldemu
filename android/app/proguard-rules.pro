# The C++ core finds its Kotlin entry points by name (Java_dev_handheldemu_NativeCore_*),
# so classes with native methods and those methods must keep their names.
-keepclasseswithmembernames,includedescriptorclasses class * {
    native <methods>;
}
-keep class dev.handheldemu.NativeCore { *; }
