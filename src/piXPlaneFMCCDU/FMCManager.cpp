/*
 This file is part of Pi-XPlane-FMC-CDU
 A Raspberry Pi-based External FMC for XPlane

 Copyright (C) 2017-2018 shahada abubakar
 <shahada@abubakar.net>

 This program is free software: you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation, either version 3 of the License, or
 (at your option) any later version.

 This program is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.

 You should have received a copy of the GNU General Public License
 along with this program.  If not, see <https://www.gnu.org/licenses/>.

 */

#include <sstream>
#include <unistd.h>
#include <functional>
#include <XPlaneBeaconListener.h>

#include "FMCManager.h"
#include "LEDs.h"

#include "Screen.h"
#include "Version.h"

#include "ZiboFMC.h"
#include "X737FMC.h"
#include "XfmcFMC.h"

using namespace std;

// initialize statics
FMCManager * FMCManager::instance = NULL;

FMCManager::FMCManager() {

	// nobody is running yet
	currentFMC = NULL;
	xplaneConnection = NULL;

	splashFMC = new SplashFMC();
	mainFMC = new MainFMC();

	timeStarted = time(NULL);

	gotoSplashFMC();

	// create all the actual FMCs
	actualFMCs.insert(pair<std::string, AbstractFMC *> ("ZIB0", new ZiboFMC(true)));
	actualFMCs.insert(pair<std::string, AbstractFMC *> ("ZIB1", new ZiboFMC(false)));
	actualFMCs.insert(pair<std::string, AbstractFMC *> ("X737", new X737FMC()));
	actualFMCs.insert(pair<std::string, AbstractFMC *> ("XFMC", new XfmcFMC()));


}


FMCManager::~FMCManager() {
	// TODO Auto-generated destructor stub
}

void FMCManager::setCurrentFMC(AbstractFMC * fmc) {
	std::lock_guard<std::recursive_mutex> lock(fmcMutex);

	if (currentFMC != NULL) {
		currentFMC->deInit();
	}

	syslog(LOG_INFO, "Switching to %s", fmc->getName().c_str());

	currentFMC = fmc;

	currentFMC->init();

}

void FMCManager::keyPressEvent(int row, int col) {
	std::lock_guard<std::recursive_mutex> lock(fmcMutex);
	currentFMC->keyPressEvent(row, col);

	// CLR key pressed, record the time
	if (row == 1 && col == 8) {
		clearKeyPressTime = time(NULL);
	} else {
		clearKeyPressTime = 0;
	}
}

void FMCManager::keyReleaseEvent(int row, int col) {
	std::lock_guard<std::recursive_mutex> lock(fmcMutex);

	currentFMC->keyReleaseEvent(row, col);

	clearKeyPressTime = 0;
}

// The rotary encoder dims the keypad backlight on every page; FMCs may
// also react to it.
void FMCManager::rotaryEncTurnEvent(int count, int delta){
	std::lock_guard<std::recursive_mutex> lock(fmcMutex);
	LEDs::getInstance()->changeBacklight(delta);
	if (currentFMC) {
		currentFMC->rotaryEncTurnEvent(count, delta);
	}
}

// Pushing the encoder toggles the backlight off / back on.
void FMCManager::rotaryEncPressEvent(){
	std::lock_guard<std::recursive_mutex> lock(fmcMutex);
	LEDs::getInstance()->toggleBacklight();
	if (currentFMC) {
		currentFMC->rotaryEncPressEvent();
	}
}
void FMCManager::tick() {
	std::lock_guard<std::recursive_mutex> lock(fmcMutex);

	time_t nowTime = time(NULL);

	// we're only ever in splashFMC on startup, so this should
	// happen only once.
	if (currentFMC == splashFMC && nowTime > timeStarted +4) {
		gotoMainFMC();
		// initialize X-Plane Beacon Listener
		XPlaneBeaconListener::getInstance()->registerNotificationCallback(
				std::bind(&FMCManager::XPlaneBeaconListener, this,
						std::placeholders::_1, std::placeholders::_2));
	}

	// if clear key pressed for more than 2 seconds
	if (clearKeyPressTime != 0 && clearKeyPressTime + 2 < nowTime) {
		clearKeyPressTime = 0;
			gotoMainFMC();
	}
}



void FMCManager::XPlaneBeaconListener(XPlaneBeaconListener::XPlaneServer server,
		bool exists) {
	std::lock_guard<std::recursive_mutex> lock(fmcMutex);

	// tell SelectFMC to update its server list.
	mainFMC->XPlaneBeaconListenerHandler(server, exists);

	syslog(LOG_INFO, "Beacon received %s with state %s",
			server.toString().c_str(), exists ? "online" : "offline");
}





void FMCManager::connectToServer(std::string host, int port) {
	std::lock_guard<std::recursive_mutex> lock(fmcMutex);

	ostringstream buf;
	buf << host << ":" << port;

	// Always stop the previous connection (it used to be kept running when
	// connecting to the same host again, leaving several connections open).
	// Delete it on a separate thread: its destructor waits for its network
	// thread, which may be waiting for fmcMutex in a callback right now.
	if (xplaneConnection != NULL) {
		syslog (LOG_INFO, "Disconnecting from %s", currentConnection.c_str());
		XPlaneExtPlaneClient::ExtPlaneClient * old = xplaneConnection;
		xplaneConnection = NULL;
		std::thread([old]() { delete old; }).detach();
	}

	currentConnection = buf.str();
	syslog (LOG_INFO, "Connecting to %s", currentConnection.c_str());

	// Callbacks arrive on the connection's network thread: take the lock
	// and drop anything from a connection that has since been replaced.
	unsigned int gen = ++connectionGeneration;
	xplaneConnection = new XPlaneExtPlaneClient::ExtPlaneClient (host, port,
			[this, gen]() {
				std::lock_guard<std::recursive_mutex> lock(fmcMutex);
				if (gen == connectionGeneration) onExtPlaneConnect();
			},
			[this, gen]() {
				std::lock_guard<std::recursive_mutex> lock(fmcMutex);
				if (gen == connectionGeneration) onExtPlaneDisconnect();
			},
			[this, gen](std::string type, std::string dataref, std::string value) {
				std::lock_guard<std::recursive_mutex> lock(fmcMutex);
				if (gen == connectionGeneration) receiveDataFromServer(type, dataref, value);
			}
	);

}





void FMCManager::receiveDataFromServer(std::string type, std::string dataref, std::string value) {
	std::lock_guard<std::recursive_mutex> lock(fmcMutex);


	// aircraft type has changed.
	if (type=="ub" && dataref=="sim/aircraft/view/acf_descrip") {
		syslog (LOG_INFO, "acf_descrip [%s]", value.c_str());

		// Zibo
		if (value == "Boeing 737-800X") {
			mainFMC->onDetectFMC ("ZIB0", true);
			mainFMC->onDetectFMC ("ZIB1", true);
		} else {
			mainFMC->onDetectFMC ("Zib0", false);
			mainFMC->onDetectFMC ("Zib1", false);
		}

		setCurrentFMC (mainFMC);
		mainFMC->refreshDisplay();

	}

	if (type=="ui" && dataref=="FJCC/UFMC/x737FMC_Version") {
		syslog (LOG_INFO, "x737FMC found!");
		mainFMC->onDetectFMC ("X737", true);
		mainFMC->refreshDisplay();
	}

	if (type=="ui" && dataref=="xfmc/Status") {
		syslog (LOG_INFO, "XFMC found!");
		mainFMC->onDetectFMC ("XFMC", true);
		mainFMC->refreshDisplay();
	}

	currentFMC->receiveDataRef(type, dataref, value);
}




void FMCManager::subscribeDataRef (std::string dataref, float accuracy) {
	std::lock_guard<std::recursive_mutex> lock(fmcMutex);

	syslog (LOG_INFO, "SUB %s %f", dataref.c_str(), accuracy);

	if (xplaneConnection != NULL) {
		ostringstream buf;
		buf << "sub " << dataref;
		if (accuracy != 0) {
			buf << " " << accuracy;
		}
		xplaneConnection->sendLine (buf.str());
	}
}


void FMCManager::unsubscribeDataRef (std::string dataref) {
	std::lock_guard<std::recursive_mutex> lock(fmcMutex);
	syslog (LOG_INFO, "UNSUB %s", dataref.c_str());
	if (xplaneConnection != NULL) {
		ostringstream buf;
		buf << "unsub " << dataref;
		xplaneConnection->sendLine (buf.str());
	}
}


void FMCManager::setDataRef (std::string dataref, string value) {
	std::lock_guard<std::recursive_mutex> lock(fmcMutex);
	syslog (LOG_INFO, "SET %s %s", dataref.c_str(), value.c_str());
	if (xplaneConnection != NULL) {
		ostringstream buf;
		buf << "set " << dataref << " " << value;
		xplaneConnection->sendLine (buf.str());
	}
}



void FMCManager::sendCommand (std::string cmd) {
	std::lock_guard<std::recursive_mutex> lock(fmcMutex);
	syslog (LOG_INFO, "CMD [%s]", cmd.c_str());
		if (xplaneConnection != NULL) {
			ostringstream buf;
			buf << "cmd once " << cmd;
			xplaneConnection->sendLine (buf.str());
		}
}

void FMCManager::setCurrentFMC(std::string fmc) {
	std::lock_guard<std::recursive_mutex> lock(fmcMutex);

	if (actualFMCs.find(fmc) != actualFMCs.end()) {
		setCurrentFMC (actualFMCs.find(fmc)->second);
	} else {
		syslog (LOG_ERR, "can't find FMC %s", fmc.c_str());
	}
}


std::vector<std::string> FMCManager::getActualFMCList () {
	std::lock_guard<std::recursive_mutex> lock(fmcMutex);

	std::vector<std::string> ret;

	for (auto fmc : actualFMCs) {
		ret.push_back (fmc.first);
	}

	return ret;
}


void FMCManager::onExtPlaneConnect() {
	std::lock_guard<std::recursive_mutex> lock(fmcMutex);

	subscribeDataRef ("sim/aircraft/view/acf_descrip");
	subscribeDataRef ("FJCC/UFMC/x737FMC_Version");
	subscribeDataRef ("xfmc/Status"); // XFMC active 0=off 1=on (bit0)

	//xplaneConnection->sendLine("sub SSG/UFMC/PRESENT");

}


void FMCManager::onExtPlaneDisconnect() {
	std::lock_guard<std::recursive_mutex> lock(fmcMutex);
	mainFMC->onExtPlaneDisconnect();
	setCurrentFMC (mainFMC);
}
