/*
 This file is part of libXPlane-ExtPlane-Client
 A C++ Library to access X-Plane via the ExtPlane Plugin

 Copyright (C) 2018 shahada abubakar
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

#include <syslog.h>
#include <thread>
#include <iostream>
#include <sstream>
#include <regex>
#include <unistd.h>

#include "XPlaneExtPlaneClient/ExtPlaneClient.h"
#include "XPlaneExtPlaneClient/Base64.h"

// initialize statics
XPlaneExtPlaneClient::ExtPlaneClient * XPlaneExtPlaneClient::ExtPlaneClient::instance = NULL;

using namespace std;

XPlaneExtPlaneClient::ExtPlaneClient::ExtPlaneClient(std::string host, int port,
		std::function<void()> _onConnect, std::function<void()> _onDisconnect,
		std::function<void(std::string, std::string, std::string)> _receivedData) {

	// register our host (as the only one)
	ostringstream buf;
	buf << host << ":" << port;
	addHost(buf.str());

	// record the callback hooks
	onConnectCallback = _onConnect;
	onDisconnectCallback = _onDisconnect;
	receivedDataCallback = _receivedData;

	debug = 1;

	loopThread = std::thread(&ExtPlaneClient::goLoop, this);

}

XPlaneExtPlaneClient::ExtPlaneClient::~ExtPlaneClient() {

	// stop the network thread and wait for it to finish, so it can't run on
	// a freed object. mainLoop() checks stopRequested at least every 10 ms.
	stopRequested = true;
	if (loopThread.joinable()) {
		if (loopThread.get_id() == std::this_thread::get_id()) {
			loopThread.detach();	// deleted from our own callback; can't join
		} else {
			loopThread.join();
		}
	}
}

void XPlaneExtPlaneClient::ExtPlaneClient::goLoop() {

	cerr << "In ExPlaneClient::goLoop" << endl;
	TCPClient::mainLoop();
	cerr << "Finished ExtPlaneClient::goLoop" << endl;
}

// May be called from any thread (sendData() locks the output buffer).
void XPlaneExtPlaneClient::ExtPlaneClient::sendLine(std::string line) {
	sendData(line + "\n");
}

void XPlaneExtPlaneClient::ExtPlaneClient::initConnection(time_t time) {
	TCPClient::initConnection(time);

}

void XPlaneExtPlaneClient::ExtPlaneClient::dropConnection(time_t time) {
	TCPClient::dropConnection(time);

	// call the callback hook
	onDisconnectCallback();
}

void XPlaneExtPlaneClient::ExtPlaneClient::processLine(time_t time,
		std::string line) {

	if (line.empty()) {
		return;
	}

	cerr << "RX " << line.size() << " [" << line << "]" << endl;

	// u{type} {dataref} {value}

	if (line == "EXTPLANE 1") {

		// call the callback hook
		onConnectCallback();

		// ask for aircraft typesa nd FMC flags
		/*
		 sendLine("sub sim/aircraft/view/acf_descrip");
		 sendLine("sub FJCC/UFMC/PRESENT");
		 sendLine("sub SSG/UFMC/PRESENT");
		 sendLine("sub xfmc/Status"); // XFMC active 0=off 1=on (bit0)
		 */

	}

	else if (line.at(0) == 'u') {

		size_t pos1 = line.find_first_of(' ', 0);
		if (pos1 == string::npos) {
			syslog(LOG_WARNING, "no initial space in [%s]", line.c_str());
		}

		size_t pos2 = line.find_first_of(' ', pos1 + 1);
		if (pos2 == string::npos) {
			syslog(LOG_WARNING, "no second space in [%s]", line.c_str());
		}

		processResponse(time, line.substr(0, pos1),
				line.substr(pos1 + 1, pos2 - pos1 - 1), line.substr(pos2 + 1));
	}
}

void XPlaneExtPlaneClient::ExtPlaneClient::processResponse(time_t time,
		std::string type, std::string dataref, std::string value) {

	// cerr << "Received Type:[" << type << "] dataref:[" << dataref << "] value:[" << value << "]" << endl;
	// cerr << "Decoded:[" << Base64::decode (value) << "]" << endl;

	// if it is base64 encoded, we decode it here.
	if (type == "ub") {
		value = Base64::decode(value);
	}

	receivedDataCallback(type, dataref, value);

}
