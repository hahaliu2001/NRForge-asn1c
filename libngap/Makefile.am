noinst_LTLIBRARIES = libngap.la
libngap_la_SOURCES = pdu.cpp pdu.hpp f1ap_pdu.cpp f1ap_pdu.hpp e1ap_pdu.cpp e1ap_pdu.hpp xnap_pdu.cpp xnap_pdu.hpp pdu_declarations.inc pdu_implementation.inc
AM_CPPFLAGS = -I$(top_srcdir)/libaper
AM_CXXFLAGS = -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion $(APER_CXXFLAGS)
override CXXFLAGS += -std=c++20
check_PROGRAMS = check_ngap_pdu check_f1ap_pdu check_e1ap_pdu check_xnap_pdu
TESTS = check_ngap_pdu check_f1ap_pdu check_e1ap_pdu check_xnap_pdu
check_ngap_pdu_SOURCES = check_pdu.cpp
check_ngap_pdu_CPPFLAGS = $(AM_CPPFLAGS) -DNDEBUG
check_ngap_pdu_LDADD = libngap.la $(top_builddir)/libaper/libaper.la
check_f1ap_pdu_SOURCES = check_f1ap_pdu.cpp
check_f1ap_pdu_CPPFLAGS = $(AM_CPPFLAGS) -DNDEBUG
check_f1ap_pdu_LDADD = libngap.la $(top_builddir)/libaper/libaper.la

check_e1ap_pdu_SOURCES = check_e1ap_pdu.cpp
check_e1ap_pdu_CPPFLAGS = $(AM_CPPFLAGS) -DNDEBUG
check_e1ap_pdu_LDADD = libngap.la $(top_builddir)/libaper/libaper.la

check_xnap_pdu_SOURCES = check_xnap_pdu.cpp
check_xnap_pdu_CPPFLAGS = $(AM_CPPFLAGS) -DNDEBUG
check_xnap_pdu_LDADD = libngap.la $(top_builddir)/libaper/libaper.la
