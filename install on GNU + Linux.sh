#!/bin/sh

if [ -f build/dosbox-conf-edit ] 
then
	chmod +x build/dosbox-conf-edit
	if cp build/dosbox-conf-edit /bin/
	then
		echo 'Installing system-wide'
		if cp icon.png /usr/share/icons/hicolor/256x256/apps/dosbox-conf-edit.png
		then
			if cp dosbox-conf-edit.desktop /usr/share/applications/
			then
				echo 'System-wide installation successful'
			else
				echo 'Installation failed'
				rm /bin/dosbox-conf-edit
				rm /usr/share/icons/hicolor/256x256/apps/dosbox-conf-edit.png
			fi
		else
			echo 'Installation failed'
			rm /bin/dosbox-conf-edit
		fi
	else
		echo 'Insufficient permissions to install system-wide'
		echo 'Installing for current user only'
		cp build/dosbox-conf-edit ~/.local/bin/
		cp icon.png ~/.local/share/icons/hicolor/256x256/apps/dosbox-conf-edit.png
		cp dosbox-conf-edit.desktop ~/.local/share/applications/
		echo 'Local installation successful'
	fi
else
	echo 'You need to compile the program before installing it'
fi
