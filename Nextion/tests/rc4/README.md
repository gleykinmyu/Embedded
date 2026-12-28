# RC4 regression fixture

This directory preserves the earlier component model, overlay, queue and callback tests.
Only nextion_event_tests, nextion_native_tests and nextion_service_tests use it.
It is neither a production target nor an API compatibility layer. Do not mix its
headers with nex.hpp. Use the RC4 tag to build existing applications unchanged.
The archived callback helper is named requestRead to distinguish it from get.
