// Application entry point. SPDX-License-Identifier: GPL-2.0-or-later
#include "qpwgraph.h"
#include "qpwgraph_main.h"
#include <QSessionManager>

int main ( int argc, char *argv[] )
{
	Q_INIT_RESOURCE(qpwgraph);

	qpwgraph_application app(argc, argv);

	if (!app.parse_args(app.arguments())) {
		app.quit();
		return 1;
	}

#ifdef CONFIG_XUNIQUE
	// Have another instance running?
	if (!app.setupServer()) {
		app.quit();
		return 2;
	}
#endif

	qpwgraph_main form;
	app.setMainWidget(&form);
	form.apply_args(&app);

	// Setup session manager shutdown (eg. logoff)...
	QObject::connect(
		&app, SIGNAL(commitDataRequest(QSessionManager&)),
		&form, SLOT(commitData(QSessionManager&)),
		Qt::DirectConnection);

	return app.exec();
}
