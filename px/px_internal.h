#pragma once

class px_application_event_handler;

px_application_event_handler& px_application_handler();

// Called by the platform backend after event dispatch and before drawing.
void dispatch_post_event_callbacks();
