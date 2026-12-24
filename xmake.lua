
includes("lib/commonlibf4")
includes(path.join(os.getenv("FUSIONFRAMEWORK_DIR") or "extern/fusion-framework-fo4", "xmake.lua"))

set_project("B21_Vehicles")
set_version("4.0.0")
set_languages("c++23")
set_encodings("utf-8")
set_warnings("allextra")

add_rules("mode.debug", "mode.releasedbg")
set_defaultmode("releasedbg")

add_requires("doctest", "nlohmann_json")

target("B21_Vehicles")
    add_rules("commonlibf4.plugin", {
        name = "B21_Vehicles",
        author = "B21",
        description = "Drivable vehicles on Fallout 4's Havok vehicle physics"
    })
    set_basename("B21_Vehicles")
    set_installdir("$(projectdir)")
    add_files("src/**.cpp")
    add_headerfiles("src/**.h")
    add_rules("utils.bin2c", { extensions = { ".toml" } })
    add_files("B21_Vehicles.toml")
    add_includedirs("src")
    add_includedirs(path.join(os.getenv("FUSIONHUD_DIR") or ".", "include"))
    fusionframework_use()
    fusionui_use()
    add_packages("nlohmann_json")
    add_defines("COMMONLIB_RUNTIMECOUNT=3")
    add_shflags("/PDBALTPATH:B21_Vehicles.pdb", { force = true })
    add_shflags("/PDBSTRIPPED:$(builddir)/B21_Vehicles.stripped.pdb", { force = true })
    set_pcxxheader("src/pch.h")

    after_build(function (target)
        local plugin_dir = path.join(os.projectdir(), "F4SE/Plugins")
        os.mkdir(plugin_dir)
        os.cp(target:targetfile(), plugin_dir)
        if os.isdir(path.join(os.projectdir(), "assets/translations")) then os.cp(path.join(os.projectdir(), "assets/translations/B21_Vehicles_*.txt"), plugin_dir) end
        os.cp(path.join(os.projectdir(), "B21_Vehicles.toml"), plugin_dir)
        if os.isfile(target:symbolfile()) then
            os.cp(target:symbolfile(), plugin_dir)
        end
        os.mkdir(path.join(plugin_dir, "B21_Vehicles"))
        for _, name in ipairs({"Horse.json", "Horse.clips", "Brahmin.json", "Brahmin.clips"}) do
            os.tryrm(path.join(plugin_dir, "B21_Vehicles", name))
        end
        os.cp(path.join(os.projectdir(), "catalog/*.json"), path.join(plugin_dir, "B21_Vehicles"))
        os.cp(path.join(os.projectdir(), "catalog/*.clips"), path.join(plugin_dir, "B21_Vehicles"))
        os.tryrm(path.join(plugin_dir, "B21_Vehicles/Mods"))
        os.cp(path.join(os.projectdir(), "vmods"), path.join(plugin_dir, "B21_Vehicles/Mods"))
        os.mkdir(path.join(plugin_dir, "B21_Vehicles/Pumps"))
        os.cp(path.join(os.projectdir(), "pumps/*.json"), path.join(plugin_dir, "B21_Vehicles/Pumps"))
        os.mkdir(path.join(plugin_dir, "FusionFramework/ModelSwaps"))
        os.cp(path.join(os.projectdir(), "assets/ModelSwaps/*.json"), path.join(plugin_dir, "FusionFramework/ModelSwaps"))
        os.mkdir(path.join(plugin_dir, "FusionHUD/WorkshopIcons"))
        os.cp(path.join(os.projectdir(), "workshopicons/*.json"), path.join(plugin_dir, "FusionHUD/WorkshopIcons"))
        os.mkdir(path.join(plugin_dir, "FusionUI/icons"))
        os.cp(path.join(os.projectdir(), "mapicons/b21_vehicles.*"), path.join(plugin_dir, "FusionUI/icons"))
        os.mkdir(path.join(plugin_dir, "FusionHUD/IconLibraries"))
        os.cp(path.join(os.projectdir(), "itemicons/B21_Vehicles.json"), path.join(plugin_dir, "FusionHUD/IconLibraries"))
        os.cp(path.join(os.projectdir(), "itemicons/B21_Vehicles.png"), path.join(plugin_dir, "FusionHUD/IconLibraries"))
        os.mkdir(path.join(plugin_dir, "FusionHUD/icons"))
        os.cp(path.join(os.projectdir(), "itemicons/B21_Vehicles.esp.json"), path.join(plugin_dir, "FusionHUD/icons"))
    end)

