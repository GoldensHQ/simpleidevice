#pragma once

#if defined(_WIN32)

#include <string>
#include <vector>
#include <windows.h>

using namespace std;

// Windows implementation of the iconv conversion class used by zsign on Windows.
// Converts between UTF-8 and the system ANSI code page (CP_ACP) using Win32 API.
// Returned pointers remain valid for the lifetime of the iconv instance.
class iconv
{
public:
	iconv() {}
	~iconv() {}

	const char* U82A(const char* utf8)
	{
		if (!utf8) return "";
		int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0);
		if (wlen <= 0) return "";
		vector<wchar_t> wbuf(static_cast<size_t>(wlen));
		MultiByteToWideChar(CP_UTF8, 0, utf8, -1, wbuf.data(), wlen);
		int alen = WideCharToMultiByte(CP_ACP, 0, wbuf.data(), -1, NULL, 0, NULL, NULL);
		if (alen <= 0) return "";
		vector<char> abuf(static_cast<size_t>(alen));
		WideCharToMultiByte(CP_ACP, 0, wbuf.data(), -1, abuf.data(), alen, NULL, NULL);
		m_arrAnsi.push_back(_strdup(abuf.data()));
		return m_arrAnsi.back();
	}

	const char* U82A(const string& utf8)
	{
		return U82A(utf8.c_str());
	}

	const char* A2U8(const char* ansi)
	{
		if (!ansi) return "";
		int wlen = MultiByteToWideChar(CP_ACP, 0, ansi, -1, NULL, 0);
		if (wlen <= 0) return "";
		vector<wchar_t> wbuf(static_cast<size_t>(wlen));
		MultiByteToWideChar(CP_ACP, 0, ansi, -1, wbuf.data(), wlen);
		int ulen = WideCharToMultiByte(CP_UTF8, 0, wbuf.data(), -1, NULL, 0, NULL, NULL);
		if (ulen <= 0) return "";
		vector<char> ubuf(static_cast<size_t>(ulen));
		WideCharToMultiByte(CP_UTF8, 0, wbuf.data(), -1, ubuf.data(), ulen, NULL, NULL);
		m_arrAnsi.push_back(_strdup(ubuf.data()));
		return m_arrAnsi.back();
	}

	const char* A2U8(const string& ansi)
	{
		return A2U8(ansi.c_str());
	}

private:
	vector<char*> m_arrAnsi;
};

#endif // _WIN32
