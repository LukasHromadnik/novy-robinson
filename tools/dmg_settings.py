# Layout of the installer window, read by dmgbuild (see dmg.sh)
import unicodedata

app = defines["app"]
name = "Nový Robinson.app"
format = "UDZO"
filesystem = "HFS+"
files = [(app, name)]
symlinks = {"Applications": "/Applications"}
icon = "icon.icns"
background = "build/dmg/background.png"
window_rect = ((300, 200), (600, 412))
default_view = "icon-view"
show_toolbar = show_status_bar = show_tab_view = show_pathbar = show_sidebar = False
icon_size = 128
text_size = 14
# HFS+ stores "ý" as two characters, and Finder finds the position only under that name.
# Hidden files go below the window, for people whose Finder shows them.
icon_locations = {unicodedata.normalize("NFD", name): (150, 170), "Applications": (450, 170),
                  ".background.tiff": (150, 700), ".VolumeIcon.icns": (300, 700), ".DS_Store": (450, 700), ".fseventsd": (150, 900), ".Trashes": (300, 900)}
