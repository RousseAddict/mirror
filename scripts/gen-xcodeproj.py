#!/usr/bin/env python3
"""gen-xcodeproj.py — writes app/mirror.xcodeproj/project.pbxproj from the files in app/mirror/.

Deterministic object IDs (hash of path + role), same minimal shape as the sibling projects
(vpnold): one app target, Sources + Frameworks + Resources phases, generated Info.plist.
Re-run after adding or removing a source/resource file:  python3 scripts/gen-xcodeproj.py
"""
import hashlib, os, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "app", "mirror")
OUT = os.path.join(ROOT, "app", "mirror.xcodeproj")
NAME = "mirror"
BUNDLE_ID = "rousseaddict.mirror"


def oid(*parts):
    return hashlib.md5("/".join(parts).encode()).hexdigest()[:24].upper()


files = sorted(f for f in os.listdir(SRC) if not f.startswith("."))
# app/mirror/icons/: rendered by scripts/build-icons.sh; Xcode copies them flat into the bundle
ICONS = os.path.join(SRC, "icons")
if os.path.isdir(ICONS):
    files += sorted("icons/" + f for f in os.listdir(ICONS) if not f.startswith("."))
swift = [f for f in files if f.endswith(".swift")]
csrc = [f for f in files if f.endswith(".c")]
headers = [f for f in files if f.endswith(".h")]
res = [f for f in files if f.endswith(".png") or f.endswith(".txt")]

ftype = {".swift": "sourcecode.swift", ".c": "sourcecode.c.c", ".h": "sourcecode.c.h", ".png": "image.png",
         ".txt": "text"}

P_ROOT, P_MAIN, P_PRODUCTS, P_GROUP = oid("project"), oid("group", "main"), oid("group", "products"), oid("group", NAME)
T, P_APP = oid("target"), oid("product")
PH_SRC, PH_FW, PH_RES = oid("phase", "src"), oid("phase", "fw"), oid("phase", "res")
CL_PROJ, CL_TGT = oid("cfglist", "proj"), oid("cfglist", "tgt")
CF = {k: oid("cfg", k) for k in ("pd", "pr", "td", "tr")}

L = []
w = L.append
w("// !$*UTF8*$!\n{\n\tarchiveVersion = 1;\n\tclasses = {\n\t};\n\tobjectVersion = 55;\n\tobjects = {\n")

w("/* Begin PBXBuildFile section */\n")
for f in swift + csrc:
    w(f'\t\t{oid("bf", f)} /* {f} in Sources */ = {{isa = PBXBuildFile; fileRef = {oid("fr", f)} /* {f} */; }};\n')
for f in res:
    w(f'\t\t{oid("bf", f)} /* {f} in Resources */ = {{isa = PBXBuildFile; fileRef = {oid("fr", f)} /* {f} */; }};\n')
w("/* End PBXBuildFile section */\n\n")

w("/* Begin PBXFileReference section */\n")
w(f'\t\t{P_APP} /* {NAME}.app */ = {{isa = PBXFileReference; explicitFileType = wrapper.application; includeInIndex = 0; path = {NAME}.app; sourceTree = BUILT_PRODUCTS_DIR; }};\n')
for f in files:
    ext = os.path.splitext(f)[1]
    if ext not in ftype:
        continue
    w(f'\t\t{oid("fr", f)} /* {f} */ = {{isa = PBXFileReference; lastKnownFileType = {ftype[ext]}; path = "{f}"; sourceTree = "<group>"; }};\n')
w("/* End PBXFileReference section */\n\n")

w(f"/* Begin PBXFrameworksBuildPhase section */\n\t\t{PH_FW} /* Frameworks */ = {{\n\t\t\tisa = PBXFrameworksBuildPhase;\n\t\t\tbuildActionMask = 2147483647;\n\t\t\tfiles = (\n\t\t\t);\n\t\t\trunOnlyForDeploymentPostprocessing = 0;\n\t\t}};\n/* End PBXFrameworksBuildPhase section */\n\n")

w("/* Begin PBXGroup section */\n")
w(f"\t\t{P_MAIN} = {{\n\t\t\tisa = PBXGroup;\n\t\t\tchildren = (\n\t\t\t\t{P_GROUP} /* {NAME} */,\n\t\t\t\t{P_PRODUCTS} /* Products */,\n\t\t\t);\n\t\t\tsourceTree = \"<group>\";\n\t\t}};\n")
w(f"\t\t{P_PRODUCTS} /* Products */ = {{\n\t\t\tisa = PBXGroup;\n\t\t\tchildren = (\n\t\t\t\t{P_APP} /* {NAME}.app */,\n\t\t\t);\n\t\t\tname = Products;\n\t\t\tsourceTree = \"<group>\";\n\t\t}};\n")
w(f"\t\t{P_GROUP} /* {NAME} */ = {{\n\t\t\tisa = PBXGroup;\n\t\t\tchildren = (\n")
for f in files:
    if os.path.splitext(f)[1] in ftype:
        w(f'\t\t\t\t{oid("fr", f)} /* {f} */,\n')
w(f"\t\t\t);\n\t\t\tpath = {NAME};\n\t\t\tsourceTree = \"<group>\";\n\t\t}};\n/* End PBXGroup section */\n\n")

w(f"""/* Begin PBXNativeTarget section */
\t\t{T} /* {NAME} */ = {{
\t\t\tisa = PBXNativeTarget;
\t\t\tbuildConfigurationList = {CL_TGT};
\t\t\tbuildPhases = (
\t\t\t\t{PH_SRC} /* Sources */,
\t\t\t\t{PH_FW} /* Frameworks */,
\t\t\t\t{PH_RES} /* Resources */,
\t\t\t);
\t\t\tbuildRules = (
\t\t\t);
\t\t\tdependencies = (
\t\t\t);
\t\t\tname = {NAME};
\t\t\tproductName = {NAME};
\t\t\tproductReference = {P_APP} /* {NAME}.app */;
\t\t\tproductType = "com.apple.product-type.application";
\t\t}};
/* End PBXNativeTarget section */

/* Begin PBXProject section */
\t\t{P_ROOT} /* Project object */ = {{
\t\t\tisa = PBXProject;
\t\t\tattributes = {{
\t\t\t\tBuildIndependentTargetsInParallel = 1;
\t\t\t\tLastSwiftUpdateCheck = 1320;
\t\t\t\tLastUpgradeCheck = 1320;
\t\t\t}};
\t\t\tbuildConfigurationList = {CL_PROJ};
\t\t\tcompatibilityVersion = "Xcode 13.0";
\t\t\tdevelopmentRegion = en;
\t\t\thasScannedForEncodings = 0;
\t\t\tknownRegions = (
\t\t\t\ten,
\t\t\t\tBase,
\t\t\t);
\t\t\tmainGroup = {P_MAIN};
\t\t\tproductRefGroup = {P_PRODUCTS} /* Products */;
\t\t\tprojectDirPath = "";
\t\t\tprojectRoot = "";
\t\t\ttargets = (
\t\t\t\t{T} /* {NAME} */,
\t\t\t);
\t\t}};
/* End PBXProject section */

""")

w(f"/* Begin PBXResourcesBuildPhase section */\n\t\t{PH_RES} /* Resources */ = {{\n\t\t\tisa = PBXResourcesBuildPhase;\n\t\t\tbuildActionMask = 2147483647;\n\t\t\tfiles = (\n")
for f in res:
    w(f'\t\t\t\t{oid("bf", f)} /* {f} in Resources */,\n')
w("\t\t\t);\n\t\t\trunOnlyForDeploymentPostprocessing = 0;\n\t\t};\n/* End PBXResourcesBuildPhase section */\n\n")

w(f"/* Begin PBXSourcesBuildPhase section */\n\t\t{PH_SRC} /* Sources */ = {{\n\t\t\tisa = PBXSourcesBuildPhase;\n\t\t\tbuildActionMask = 2147483647;\n\t\t\tfiles = (\n")
for f in swift + csrc:
    w(f'\t\t\t\t{oid("bf", f)} /* {f} in Sources */,\n')
w("\t\t\t);\n\t\t\trunOnlyForDeploymentPostprocessing = 0;\n\t\t};\n/* End PBXSourcesBuildPhase section */\n\n")

LIBS = "-lmirror -lssl -lcrypto -lz -framework ImageIO -framework CoreGraphics"
proj_common = """\t\t\t\tALWAYS_SEARCH_USER_PATHS = NO;
\t\t\t\tCLANG_ENABLE_MODULES = YES;
\t\t\t\tCLANG_ENABLE_OBJC_ARC = YES;
\t\t\t\tCOPY_PHASE_STRIP = NO;
\t\t\t\tENABLE_BITCODE = NO;
\t\t\t\tENABLE_STRICT_OBJC_MSGSEND = YES;
\t\t\t\tGCC_C_LANGUAGE_STANDARD = gnu11;
\t\t\t\tIPHONEOS_DEPLOYMENT_TARGET = 7.0;
\t\t\t\tSDKROOT = iphoneos;
"""
tgt_common = f"""\t\t\t\tCODE_SIGN_STYLE = Automatic;
\t\t\t\tCURRENT_PROJECT_VERSION = 1;
\t\t\t\tGENERATE_INFOPLIST_FILE = YES;
\t\t\t\tINFOPLIST_KEY_CFBundleDisplayName = {NAME};
\t\t\t\tINFOPLIST_KEY_UISupportedInterfaceOrientations_iPhone = UIInterfaceOrientationPortrait;
\t\t\t\tHEADER_SEARCH_PATHS = (
\t\t\t\t\t"$(SRCROOT)/../core/include",
\t\t\t\t\t"$(SRCROOT)/../ThirdParty/openssl/include",
\t\t\t\t);
\t\t\t\tLIBRARY_SEARCH_PATHS = (
\t\t\t\t\t"$(SRCROOT)/../build/ios",
\t\t\t\t\t"$(SRCROOT)/../ThirdParty/openssl/lib",
\t\t\t\t);
\t\t\t\tOTHER_LDFLAGS = "{LIBS}";
\t\t\t\t"OTHER_LDFLAGS[arch=armv7]" = "{LIBS} -latomicshim";
\t\t\t\tLD_RUNPATH_SEARCH_PATHS = (
\t\t\t\t\t"$(inherited)",
\t\t\t\t\t"@executable_path/Frameworks",
\t\t\t\t);
\t\t\t\tMARKETING_VERSION = 1.0;
\t\t\t\tPRODUCT_BUNDLE_IDENTIFIER = {BUNDLE_ID};
\t\t\t\tPRODUCT_NAME = "$(TARGET_NAME)";
\t\t\t\tSWIFT_OBJC_BRIDGING_HEADER = "{NAME}/{NAME}-Bridging-Header.h";
\t\t\t\tSWIFT_VERSION = 5.0;
\t\t\t\tTARGETED_DEVICE_FAMILY = 1;
"""
w("/* Begin XCBuildConfiguration section */\n")
w(f"\t\t{CF['pd']} /* Debug */ = {{\n\t\t\tisa = XCBuildConfiguration;\n\t\t\tbuildSettings = {{\n{proj_common}\t\t\t\tDEBUG_INFORMATION_FORMAT = dwarf;\n\t\t\t\tGCC_OPTIMIZATION_LEVEL = 0;\n\t\t\t\tONLY_ACTIVE_ARCH = NO;\n\t\t\t\tSWIFT_OPTIMIZATION_LEVEL = \"-Onone\";\n\t\t\t}};\n\t\t\tname = Debug;\n\t\t}};\n")
w(f"\t\t{CF['pr']} /* Release */ = {{\n\t\t\tisa = XCBuildConfiguration;\n\t\t\tbuildSettings = {{\n{proj_common}\t\t\t\tDEBUG_INFORMATION_FORMAT = \"dwarf-with-dsym\";\n\t\t\t\tSWIFT_COMPILATION_MODE = wholemodule;\n\t\t\t\tSWIFT_OPTIMIZATION_LEVEL = \"-O\";\n\t\t\t}};\n\t\t\tname = Release;\n\t\t}};\n")
w(f"\t\t{CF['td']} /* Debug */ = {{\n\t\t\tisa = XCBuildConfiguration;\n\t\t\tbuildSettings = {{\n{tgt_common}\t\t\t}};\n\t\t\tname = Debug;\n\t\t}};\n")
w(f"\t\t{CF['tr']} /* Release */ = {{\n\t\t\tisa = XCBuildConfiguration;\n\t\t\tbuildSettings = {{\n{tgt_common}\t\t\t}};\n\t\t\tname = Release;\n\t\t}};\n")
w("/* End XCBuildConfiguration section */\n\n")

w("/* Begin XCConfigurationList section */\n")
w(f"\t\t{CL_PROJ} = {{\n\t\t\tisa = XCConfigurationList;\n\t\t\tbuildConfigurations = (\n\t\t\t\t{CF['pd']} /* Debug */,\n\t\t\t\t{CF['pr']} /* Release */,\n\t\t\t);\n\t\t\tdefaultConfigurationIsVisible = 0;\n\t\t\tdefaultConfigurationName = Release;\n\t\t}};\n")
w(f"\t\t{CL_TGT} = {{\n\t\t\tisa = XCConfigurationList;\n\t\t\tbuildConfigurations = (\n\t\t\t\t{CF['td']} /* Debug */,\n\t\t\t\t{CF['tr']} /* Release */,\n\t\t\t);\n\t\t\tdefaultConfigurationIsVisible = 0;\n\t\t\tdefaultConfigurationName = Release;\n\t\t}};\n")
w("/* End XCConfigurationList section */\n")
w(f"\t}};\n\trootObject = {P_ROOT} /* Project object */;\n}}\n")

os.makedirs(OUT, exist_ok=True)
with open(os.path.join(OUT, "project.pbxproj"), "w") as fh:
    fh.write("".join(L))
print(f"wrote {OUT}/project.pbxproj: {len(swift)} swift, {len(csrc)} c, {len(headers)} h, {len(res)} resources")
