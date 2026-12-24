// The 367 picks, compiled in: what a session's costume tables hold, so a PC with no suit files builds the same bytes as a PC
// with all of them (doa4_suits.h, "A session"). Design names and numbers only; no game data. Every row is a suit its girl
// wears in DOAX2: the seven copies of another girl's suit (kRetired) were taken out with converter proto-4c, and their file
// numbers stay unused so that no other suit's numbers moved. A dress or a sailor uniform DOAX2 sells to every girl of one
// body type is one file on its disc, named for one of them: the others' rows carry that name and a file_tag (Wave 4).
//
// One row per suit. The order a player sees is ListClass's below, not the rows'. A row: charId; her empty model record to
// fill (own) or kAppend for a record
// appended past her block; the placeholder file pair the suit replaces; her head part's file pair (kNoPart: Tina's head is in
// the body); the DOAX2 design and colour. The same fields as a manifest line without its file sizes and hashes. Kasumi's
// vks_on_o is an append because her model 9 draws nothing. Rows 31 and up are the extra suits (files 1640-2319,
// doa4_suits_extra.h): always appended records, after every older row. suits_host_test
// compares this table with a real manifest when DOA4_SUITS_MANIFEST_REAL names one.

#pragma once

#include <charconv>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "doa4_suits_manifest.h"

namespace doa4::suits {

namespace picks {

inline constexpr int kAppend = -1;

struct Row {
  uint8_t character;
  int own_model;  // kAppend: a record appended past her block
  uint16_t body_tpr, body_cat;
  uint16_t part_tpr, part_cat;
  const char* design;
  int colour;
  // Non-null: the files are "<design>_<colour>_<file_tag>". On the seven suits that once had a copy on another girl, kept so
  // that an import made before proto-4c still matches its picks; and on the 28 shared costumes, where it is the wearer's code.
  const char* file_tag = nullptr;
};

inline constexpr Row kRows[] = {
    // Kasumi
    {5, 7, 269, 270, 509, 510, "vks_ch_d", 0},
    {5, 8, 271, 272, 509, 510, "vks_cs_a", 0},
    {5, kAppend, 273, 274, 509, 510, "vks_on_o", 0},
    {5, kAppend, 349, 350, 509, 510, "vks_hn_i", 0},
    // Ayane
    {13, kAppend, 275, 276, 543, 544, "vay_cs_b", 0},
    {13, kAppend, 211, 212, 543, 544, "vay_on_k", 0},
    {13, kAppend, 235, 236, 543, 544, "vay_sk_d", 0},
    // Hitomi
    {21, 4, 481, 482, 559, 560, "vht_cs_f", 0},
    {21, kAppend, 347, 348, 559, 560, "vht_sp_h", 0},
    {21, kAppend, 345, 346, 559, 560, "vht_on_e", 0},
    // Kokoro
    {10, 2, 321, 322, 569, 570, "vco_cs_i", 0},
    {10, kAppend, 319, 320, 569, 570, "vco_sk_c", 0},
    {10, 13, 343, 344, 569, 570, "vco_ch_f", 0},
    // Helena
    {7, 4, 295, 296, 585, 586, "vhe_cm_a", 0},
    {7, kAppend, 285, 286, 591, 592, "vhe_on_d", 0},
    {7, kAppend, 365, 366, 591, 592, "vhe_sk_a", 0},
    {7, kAppend, 383, 384, 589, 590, "vhe_dl_l", 0},
    // Lisa
    {15, kAppend, 355, 356, 545, 546, "vls_cs_h", 0},
    {15, kAppend, 353, 354, 545, 546, "vls_on_j", 1},
    {15, kAppend, 351, 352, 545, 546, "vls_sp_a", 0},
    // Christie
    {20, 2, 463, 464, 557, 558, "vcr_cs_g", 0},
    {20, 3, 465, 466, 557, 558, "vcr_on_n", 0},
    {20, kAppend, 385, 386, 557, 558, "vcr_ch_e", 0},
    {20, kAppend, 407, 408, 557, 558, "vcr_cm_c", 0},
    // Leifang
    {12, 7, 381, 382, 517, 518, "vle_cs_c", 0},
    {12, 0, 367, 368, 517, 518, "vle_on_i", 2},
    {12, 3, 373, 374, 517, 518, "vle_sk_h", 0},
    {12, 4, 375, 376, 517, 518, "vle_dl_a", 0},
    // Tina: the head is in the body
    {1, 5, 225, 226, kNoPart, kNoPart, "vtn_cs_e", 0},
    {1, kAppend, 431, 432, kNoPart, kNoPart, "vtn_ch_i", 0},
    {1, kAppend, 449, 450, kNoPart, kNoPart, "vtn_sh_c", 0},
    // The extra suits (0.4.0), files 1640-1687. Later suits may only be added after these rows and files.
    // Kasumi
    {5, kAppend, 1640, 1641, 509, 510, "vks_sp_d", 0},
    {5, kAppend, 1642, 1643, 509, 510, "vks_ch_d", 1},
    // Hitomi
    {21, kAppend, 1646, 1647, 559, 560, "vht_sh_g", 2},
    {21, kAppend, 1648, 1649, 559, 560, "vht_on_e", 3},
    // Kokoro
    {10, kAppend, 1650, 1651, 569, 570, "vco_sh_f", 0},
    {10, kAppend, 1654, 1655, 569, 570, "vco_ch_f", 1},
    {10, kAppend, 1656, 1657, 569, 570, "vco_ch_f", 2},
    // Helena
    {7, kAppend, 1658, 1659, 591, 592, "vhe_on_l", 2},
    {7, kAppend, 1660, 1661, 585, 586, "vhe_cm_a", 1},
    {7, kAppend, 1662, 1663, 591, 592, "vhe_cs_d", 0},
    // Lisa
    {15, kAppend, 1666, 1667, 545, 546, "vls_tk_a", 2},
    {15, kAppend, 1668, 1669, 545, 546, "vls_tk_a", 1},
    // Christie
    {20, kAppend, 1670, 1671, 557, 558, "vcr_sp_c", 0},
    {20, kAppend, 1672, 1673, 557, 558, "vcr_hn_c", 0},
    // Leifang
    {12, kAppend, 1676, 1677, 517, 518, "vle_tk_c", 1},
    {12, kAppend, 1678, 1679, 517, 518, "vle_sh_b", 1},
    {12, kAppend, 1680, 1681, 517, 518, "vle_sh_b", 2},
    // Tina: the head is in the body
    {1, kAppend, 1682, 1683, kNoPart, kNoPart, "vtn_on_y", 0},
    {1, kAppend, 1684, 1685, kNoPart, kNoPart, "vtn_sp_e", 2},
    {1, kAppend, 1686, 1687, kNoPart, kNoPart, "vtn_tk_b", 1},
    // Wave 1 suits (files 1688-2143): 104 missing colourways + 124 clean-design variants.
    // Kasumi
    {5, kAppend, 1688, 1689, 509, 510, "vks_ch_d", 2},
    {5, kAppend, 1690, 1691, 509, 510, "vks_cm_b", 0},
    {5, kAppend, 1692, 1693, 509, 510, "vks_cm_b", 1},
    {5, kAppend, 1694, 1695, 509, 510, "vks_cm_b", 2},
    {5, kAppend, 1696, 1697, 509, 510, "vks_cm_b", 3},
    {5, kAppend, 1698, 1699, 509, 510, "vks_dl_e", 0},
    {5, kAppend, 1700, 1701, 509, 510, "vks_dl_e", 1},
    {5, kAppend, 1702, 1703, 509, 510, "vks_dl_e", 2},
    {5, kAppend, 1704, 1705, 509, 510, "vks_dl_e", 3},
    {5, kAppend, 1706, 1707, 509, 510, "vks_dl_m", 0},
    {5, kAppend, 1708, 1709, 509, 510, "vks_dl_m", 1},
    {5, kAppend, 1710, 1711, 509, 510, "vks_dl_m", 2},
    {5, kAppend, 1712, 1713, 509, 510, "vks_dl_m", 3},
    {5, kAppend, 1714, 1715, 509, 510, "vks_hn_i", 1},
    {5, kAppend, 1716, 1717, 509, 510, "vks_hn_i", 2},
    {5, kAppend, 1718, 1719, 509, 510, "vks_on_o", 1},
    {5, kAppend, 1720, 1721, 509, 510, "vks_on_o", 2},
    {5, kAppend, 1722, 1723, 509, 510, "vks_on_o", 3},
    {5, kAppend, 1724, 1725, 509, 510, "vks_on_o", 4},
    {5, kAppend, 1726, 1727, 509, 510, "vks_sp_d", 1},
    {5, kAppend, 1728, 1729, 509, 510, "vks_sp_d", 2},
    {5, kAppend, 1730, 1731, 509, 510, "vks_wi_b", 0, "vks"},
    {5, kAppend, 1732, 1733, 509, 510, "vks_wi_b", 1},
    {5, kAppend, 1734, 1735, 509, 510, "vks_wi_b", 2},
    {5, kAppend, 1736, 1737, 509, 510, "vks_wi_b", 3},
    // Ayane
    {13, kAppend, 1738, 1739, 543, 544, "vay_ch_g", 0},
    {13, kAppend, 1740, 1741, 543, 544, "vay_ch_g", 1},
    {13, kAppend, 1742, 1743, 543, 544, "vay_ch_g", 2},
    {13, kAppend, 1744, 1745, 543, 544, "vay_ch_k", 0},
    {13, kAppend, 1746, 1747, 543, 544, "vay_ch_k", 1},
    {13, kAppend, 1748, 1749, 543, 544, "vay_ch_k", 2},
    {13, kAppend, 1750, 1751, 543, 544, "vay_dl_d", 0},
    {13, kAppend, 1752, 1753, 543, 544, "vay_dl_d", 1},
    {13, kAppend, 1754, 1755, 543, 544, "vay_dl_d", 2},
    {13, kAppend, 1756, 1757, 543, 544, "vay_dl_d", 3},
    {13, kAppend, 1758, 1759, 543, 544, "vay_dl_d", 4},
    {13, kAppend, 1760, 1761, 543, 544, "vay_dl_d", 5},
    {13, kAppend, 1762, 1763, 543, 544, "vay_dl_d", 6},
    {13, kAppend, 1764, 1765, 543, 544, "vay_dl_f", 0},
    {13, kAppend, 1766, 1767, 543, 544, "vay_dl_f", 1},
    {13, kAppend, 1768, 1769, 543, 544, "vay_dl_f", 2},
    {13, kAppend, 1770, 1771, 543, 544, "vay_dl_f", 3},
    {13, kAppend, 1772, 1773, 543, 544, "vay_dl_f", 4},
    {13, kAppend, 1774, 1775, 543, 544, "vay_dl_i", 0},
    {13, kAppend, 1776, 1777, 543, 544, "vay_dl_i", 1},
    {13, kAppend, 1778, 1779, 543, 544, "vay_dl_i", 2},
    {13, kAppend, 1780, 1781, 543, 544, "vay_dl_i", 3},
    {13, kAppend, 1782, 1783, 543, 544, "vay_dl_i", 4},
    {13, kAppend, 1784, 1785, 543, 544, "vay_on_k", 1},
    {13, kAppend, 1786, 1787, 543, 544, "vay_on_k", 2},
    {13, kAppend, 1788, 1789, 543, 544, "vay_sk_d", 1},
    {13, kAppend, 1790, 1791, 543, 544, "vay_sk_d", 2},
    {13, kAppend, 1792, 1793, 543, 544, "vay_sk_d", 3},
    {13, kAppend, 1794, 1795, 543, 544, "vay_sk_d", 4},
    {13, kAppend, 1796, 1797, 543, 544, "vay_sk_d", 5},
    {13, kAppend, 1798, 1799, 543, 544, "vay_sp_f", 0},
    {13, kAppend, 1800, 1801, 543, 544, "vay_sp_f", 1},
    {13, kAppend, 1802, 1803, 543, 544, "vay_sp_f", 2},
    {13, kAppend, 1804, 1805, 543, 544, "vay_wi_c", 0},
    {13, kAppend, 1806, 1807, 543, 544, "vay_wi_c", 1, "vay"},
    {13, kAppend, 1808, 1809, 543, 544, "vay_wi_c", 2},
    {13, kAppend, 1810, 1811, 543, 544, "vay_wi_c", 3},
    {13, kAppend, 1812, 1813, 543, 544, "vay_wi_c", 4},
    // Hitomi
    {21, kAppend, 1814, 1815, 559, 560, "vht_ch_a", 0},
    {21, kAppend, 1816, 1817, 559, 560, "vht_ch_a", 1},
    {21, kAppend, 1818, 1819, 559, 560, "vht_ch_a", 2},
    {21, kAppend, 1820, 1821, 559, 560, "vht_hn_g", 0},
    {21, kAppend, 1822, 1823, 559, 560, "vht_hn_g", 1},
    {21, kAppend, 1824, 1825, 559, 560, "vht_hn_g", 2},
    {21, kAppend, 1826, 1827, 559, 560, "vht_on_e", 1},
    {21, kAppend, 1828, 1829, 559, 560, "vht_on_e", 2},
    {21, kAppend, 1830, 1831, 559, 560, "vht_sh_d", 0},
    {21, kAppend, 1832, 1833, 559, 560, "vht_sh_d", 1},
    {21, kAppend, 1834, 1835, 559, 560, "vht_sh_d", 2},
    {21, kAppend, 1836, 1837, 559, 560, "vht_sh_d", 3},
    {21, kAppend, 1838, 1839, 559, 560, "vht_sh_g", 0},
    {21, kAppend, 1840, 1841, 559, 560, "vht_sh_g", 1},
    {21, kAppend, 1842, 1843, 559, 560, "vht_sp_h", 1},
    {21, kAppend, 1844, 1845, 559, 560, "vht_sp_h", 2},
    // Kokoro
    {10, kAppend, 1846, 1847, 569, 570, "vco_ch_b", 0},
    {10, kAppend, 1848, 1849, 569, 570, "vco_ch_b", 1},
    {10, kAppend, 1850, 1851, 569, 570, "vco_ch_b", 2},
    {10, kAppend, 1852, 1853, 569, 570, "vco_ch_c", 0},
    {10, kAppend, 1854, 1855, 569, 570, "vco_ch_c", 1},
    {10, kAppend, 1856, 1857, 569, 570, "vco_ch_c", 2},
    {10, kAppend, 1858, 1859, 569, 570, "vco_ch_c", 3},
    {10, kAppend, 1860, 1861, 569, 570, "vco_dl_g", 0},
    {10, kAppend, 1862, 1863, 569, 570, "vco_dl_g", 1},
    {10, kAppend, 1864, 1865, 569, 570, "vco_dl_g", 2},
    {10, kAppend, 1866, 1867, 569, 570, "vco_dl_g", 3},
    {10, kAppend, 1868, 1869, 569, 570, "vco_dl_g", 4},
    {10, kAppend, 1870, 1871, 569, 570, "vco_dl_h", 0},
    {10, kAppend, 1872, 1873, 569, 570, "vco_dl_h", 1},
    {10, kAppend, 1874, 1875, 569, 570, "vco_dl_h", 2},
    {10, kAppend, 1876, 1877, 569, 570, "vco_dl_h", 3},
    {10, kAppend, 1878, 1879, 569, 570, "vco_dl_h", 4},
    {10, kAppend, 1880, 1881, 569, 570, "vco_sh_e", 0},
    {10, kAppend, 1882, 1883, 569, 570, "vco_sh_e", 1},
    {10, kAppend, 1884, 1885, 569, 570, "vco_sh_e", 2},
    {10, kAppend, 1886, 1887, 569, 570, "vco_sh_e", 3},
    {10, kAppend, 1888, 1889, 569, 570, "vco_sh_e", 4},
    {10, kAppend, 1890, 1891, 569, 570, "vco_sh_e", 5},
    {10, kAppend, 1892, 1893, 569, 570, "vco_sh_f", 1},
    {10, kAppend, 1894, 1895, 569, 570, "vco_sh_f", 2},
    {10, kAppend, 1896, 1897, 569, 570, "vco_sk_c", 1},
    {10, kAppend, 1898, 1899, 569, 570, "vco_sk_c", 2},
    {10, kAppend, 1900, 1901, 569, 570, "vco_sk_c", 3},
    {10, kAppend, 1902, 1903, 569, 570, "vco_sk_c", 4},
    {10, kAppend, 1904, 1905, 569, 570, "vco_sk_c", 5},
    {10, kAppend, 1906, 1907, 569, 570, "vco_sk_c", 6},
    {10, kAppend, 1908, 1909, 569, 570, "vco_sk_c", 7},
    {10, kAppend, 1910, 1911, 569, 570, "vco_sp_b", 0},
    {10, kAppend, 1912, 1913, 569, 570, "vco_sp_b", 1},
    {10, kAppend, 1914, 1915, 569, 570, "vco_sp_b", 2},
    {10, kAppend, 1916, 1917, 569, 570, "vco_sp_b", 3},
    // Helena
    {7, kAppend, 1918, 1919, 585, 586, "vhe_cm_a", 2},
    {7, kAppend, 1920, 1921, 591, 592, "vhe_dl_k", 0},
    {7, kAppend, 1922, 1923, 591, 592, "vhe_dl_k", 1},
    {7, kAppend, 1924, 1925, 591, 592, "vhe_dl_k", 2},
    {7, kAppend, 1926, 1927, 589, 590, "vhe_dl_l", 1},
    {7, kAppend, 1928, 1929, 589, 590, "vhe_dl_l", 2},
    {7, kAppend, 1930, 1931, 591, 592, "vhe_hn_b", 0},
    {7, kAppend, 1932, 1933, 591, 592, "vhe_hn_b", 1},
    {7, kAppend, 1934, 1935, 591, 592, "vhe_hn_b", 2},
    {7, kAppend, 1936, 1937, 591, 592, "vhe_on_c", 0, "vhe"},
    {7, kAppend, 1938, 1939, 591, 592, "vhe_on_c", 1},
    {7, kAppend, 1940, 1941, 591, 592, "vhe_on_c", 2},
    {7, kAppend, 1942, 1943, 591, 592, "vhe_on_c", 3},
    {7, kAppend, 1944, 1945, 591, 592, "vhe_on_d", 1},
    {7, kAppend, 1946, 1947, 591, 592, "vhe_on_d", 2},
    {7, kAppend, 1948, 1949, 591, 592, "vhe_on_l", 0, "vhe"},
    {7, kAppend, 1950, 1951, 591, 592, "vhe_on_l", 1},
    {7, kAppend, 1952, 1953, 591, 592, "vhe_sk_a", 1},
    {7, kAppend, 1954, 1955, 591, 592, "vhe_sk_a", 2},
    {7, kAppend, 1956, 1957, 591, 592, "vhe_sk_a", 3},
    {7, kAppend, 1958, 1959, 591, 592, "vhe_sk_a", 4},
    {7, kAppend, 1960, 1961, 591, 592, "vhe_sk_a", 5},
    // Lisa
    {15, kAppend, 1962, 1963, 545, 546, "vls_dl_b", 0},
    {15, kAppend, 1964, 1965, 545, 546, "vls_dl_b", 1},
    {15, kAppend, 1966, 1967, 545, 546, "vls_dl_b", 2},
    {15, kAppend, 1968, 1969, 545, 546, "vls_dl_j", 0},
    {15, kAppend, 1970, 1971, 545, 546, "vls_dl_j", 1},
    {15, kAppend, 1972, 1973, 545, 546, "vls_dl_j", 2},
    {15, kAppend, 1974, 1975, 545, 546, "vls_dl_n", 0},
    {15, kAppend, 1976, 1977, 545, 546, "vls_dl_n", 1},
    {15, kAppend, 1978, 1979, 545, 546, "vls_dl_n", 2},
    {15, kAppend, 1980, 1981, 545, 546, "vls_on_b", 0},
    {15, kAppend, 1982, 1983, 545, 546, "vls_on_b", 1, "vls"},
    {15, kAppend, 1984, 1985, 545, 546, "vls_on_b", 2},
    {15, kAppend, 1986, 1987, 545, 546, "vls_on_h", 0},
    {15, kAppend, 1988, 1989, 545, 546, "vls_on_h", 1},
    {15, kAppend, 1990, 1991, 545, 546, "vls_on_h", 2},
    {15, kAppend, 1992, 1993, 545, 546, "vls_on_j", 0},
    {15, kAppend, 1994, 1995, 545, 546, "vls_on_j", 2},
    {15, kAppend, 1996, 1997, 545, 546, "vls_sp_a", 1},
    {15, kAppend, 1998, 1999, 545, 546, "vls_sp_a", 2},
    {15, kAppend, 2000, 2001, 545, 546, "vls_tk_a", 0},
    {15, kAppend, 2002, 2003, 545, 546, "vls_vs_a", 0},
    {15, kAppend, 2004, 2005, 545, 546, "vls_vs_c", 0},
    // Christie
    {20, kAppend, 2006, 2007, 557, 558, "vcr_ch_e", 1},
    {20, kAppend, 2008, 2009, 557, 558, "vcr_ch_e", 2},
    {20, kAppend, 2010, 2011, 557, 558, "vcr_cm_c", 1},
    {20, kAppend, 2012, 2013, 557, 558, "vcr_cm_c", 2},
    {20, kAppend, 2014, 2015, 557, 558, "vcr_hn_c", 1},
    {20, kAppend, 2016, 2017, 557, 558, "vcr_hn_c", 2},
    {20, kAppend, 2018, 2019, 557, 558, "vcr_hn_c", 3},
    {20, kAppend, 2020, 2021, 557, 558, "vcr_hn_h", 0},
    {20, kAppend, 2022, 2023, 557, 558, "vcr_hn_h", 1},
    {20, kAppend, 2024, 2025, 557, 558, "vcr_hn_h", 2},
    {20, kAppend, 2026, 2027, 557, 558, "vcr_on_g", 0},
    {20, kAppend, 2028, 2029, 557, 558, "vcr_on_g", 1},
    {20, kAppend, 2030, 2031, 557, 558, "vcr_on_g", 2},
    {20, kAppend, 2032, 2033, 557, 558, "vcr_on_n", 1},
    {20, kAppend, 2034, 2035, 557, 558, "vcr_on_n", 2},
    {20, kAppend, 2036, 2037, 557, 558, "vcr_sp_c", 1},
    {20, kAppend, 2038, 2039, 557, 558, "vcr_sp_c", 2},
    {20, kAppend, 2040, 2041, 557, 558, "vcr_tk_f", 0},
    {20, kAppend, 2042, 2043, 557, 558, "vcr_tk_f", 1},
    {20, kAppend, 2044, 2045, 557, 558, "vcr_tk_f", 2},
    {20, kAppend, 2046, 2047, 557, 558, "vcr_vs_b", 0},
    {20, kAppend, 2048, 2049, 557, 558, "vcr_wi_a", 0},
    {20, kAppend, 2050, 2051, 557, 558, "vcr_wi_a", 1},
    {20, kAppend, 2052, 2053, 557, 558, "vcr_wi_a", 2},
    // Leifang
    {12, kAppend, 2054, 2055, 517, 518, "vle_ch_j", 0},
    {12, kAppend, 2056, 2057, 517, 518, "vle_ch_j", 1},
    {12, kAppend, 2058, 2059, 517, 518, "vle_ch_j", 2},
    {12, kAppend, 2060, 2061, 517, 518, "vle_dl_a", 1},
    {12, kAppend, 2062, 2063, 517, 518, "vle_dl_a", 2},
    {12, kAppend, 2064, 2065, 517, 518, "vle_hn_a", 0, "vle"},
    {12, kAppend, 2066, 2067, 517, 518, "vle_hn_a", 1},
    {12, kAppend, 2068, 2069, 517, 518, "vle_hn_a", 2},
    {12, kAppend, 2070, 2071, 517, 518, "vle_on_i", 0},
    {12, kAppend, 2072, 2073, 517, 518, "vle_on_i", 1},
    {12, kAppend, 2074, 2075, 517, 518, "vle_on_i", 3},
    {12, kAppend, 2076, 2077, 517, 518, "vle_on_i", 4},
    {12, kAppend, 2078, 2079, 517, 518, "vle_sh_b", 0},
    {12, kAppend, 2080, 2081, 517, 518, "vle_sk_h", 1},
    {12, kAppend, 2082, 2083, 517, 518, "vle_sk_h", 2},
    {12, kAppend, 2084, 2085, 517, 518, "vle_tk_c", 0},
    {12, kAppend, 2086, 2087, 517, 518, "vle_tk_c", 2},
    // Tina: the head is in the body
    {1, kAppend, 2088, 2089, kNoPart, kNoPart, "vtn_ch_h", 0},
    {1, kAppend, 2090, 2091, kNoPart, kNoPart, "vtn_ch_h", 1},
    {1, kAppend, 2092, 2093, kNoPart, kNoPart, "vtn_ch_h", 2},
    {1, kAppend, 2094, 2095, kNoPart, kNoPart, "vtn_ch_h", 3},
    {1, kAppend, 2096, 2097, kNoPart, kNoPart, "vtn_ch_i", 1},
    {1, kAppend, 2098, 2099, kNoPart, kNoPart, "vtn_ch_i", 2},
    {1, kAppend, 2100, 2101, kNoPart, kNoPart, "vtn_dl_c", 0},
    {1, kAppend, 2102, 2103, kNoPart, kNoPart, "vtn_dl_c", 1},
    {1, kAppend, 2104, 2105, kNoPart, kNoPart, "vtn_dl_c", 2},
    {1, kAppend, 2106, 2107, kNoPart, kNoPart, "vtn_on_a", 0},
    {1, kAppend, 2108, 2109, kNoPart, kNoPart, "vtn_on_a", 1},
    {1, kAppend, 2110, 2111, kNoPart, kNoPart, "vtn_on_a", 2},
    {1, kAppend, 2112, 2113, kNoPart, kNoPart, "vtn_on_m", 0},
    {1, kAppend, 2114, 2115, kNoPart, kNoPart, "vtn_on_m", 1, "vtn"},
    {1, kAppend, 2116, 2117, kNoPart, kNoPart, "vtn_on_m", 2},
    {1, kAppend, 2118, 2119, kNoPart, kNoPart, "vtn_on_m", 3},
    {1, kAppend, 2120, 2121, kNoPart, kNoPart, "vtn_on_m", 4},
    {1, kAppend, 2122, 2123, kNoPart, kNoPart, "vtn_on_y", 1},
    {1, kAppend, 2124, 2125, kNoPart, kNoPart, "vtn_on_y", 2},
    {1, kAppend, 2126, 2127, kNoPart, kNoPart, "vtn_sh_c", 1},
    {1, kAppend, 2128, 2129, kNoPart, kNoPart, "vtn_sh_c", 2},
    {1, kAppend, 2130, 2131, kNoPart, kNoPart, "vtn_sp_e", 0},
    {1, kAppend, 2132, 2133, kNoPart, kNoPart, "vtn_sp_e", 1},
    {1, kAppend, 2134, 2135, kNoPart, kNoPart, "vtn_tk_b", 0},
    {1, kAppend, 2136, 2137, kNoPart, kNoPart, "vtn_tk_b", 2},
    {1, kAppend, 2138, 2139, kNoPart, kNoPart, "vtn_tk_e", 0},
    {1, kAppend, 2140, 2141, kNoPart, kNoPart, "vtn_tk_e", 1},
    {1, kAppend, 2142, 2143, kNoPart, kNoPart, "vtn_tk_e", 2},
    // Wave 2 suits (files 2144-2225): 41 authored-cloth variants across 13 designs.
    // Kasumi
    {5, kAppend, 2144, 2145, 509, 510, "vks_on_p", 0},
    {5, kAppend, 2146, 2147, 509, 510, "vks_on_p", 1},
    {5, kAppend, 2148, 2149, 509, 510, "vks_on_p", 2},
    {5, kAppend, 2150, 2151, 509, 510, "vks_on_p", 3},
    {5, kAppend, 2152, 2153, 509, 510, "vks_on_p", 4},
    {5, kAppend, 2154, 2155, 509, 510, "vks_sk_f", 0},
    {5, kAppend, 2156, 2157, 509, 510, "vks_sk_f", 1},
    // Hitomi
    {21, kAppend, 2158, 2159, 559, 560, "vht_sk_k", 0},
    {21, kAppend, 2160, 2161, 559, 560, "vht_sk_k", 1},
    {21, kAppend, 2162, 2163, 559, 560, "vht_sp_g", 0},
    {21, kAppend, 2164, 2165, 559, 560, "vht_sp_g", 1},
    {21, kAppend, 2166, 2167, 559, 560, "vht_sp_g", 2},
    // Kokoro
    {10, kAppend, 2168, 2169, 569, 570, "vco_cs_j", 0},
    {10, kAppend, 2170, 2171, 569, 570, "vco_cs_j", 1},
    // Helena
    {7, kAppend, 2172, 2173, 591, 592, "vhe_on_r", 0},
    {7, kAppend, 2174, 2175, 591, 592, "vhe_on_r", 1},
    {7, kAppend, 2176, 2177, 591, 592, "vhe_on_r", 2},
    {7, kAppend, 2178, 2179, 591, 592, "vhe_on_r", 3},
    {7, kAppend, 2180, 2181, 591, 592, "vhe_on_r", 4},
    {7, kAppend, 2182, 2183, 591, 592, "vhe_sh_a", 0},
    {7, kAppend, 2184, 2185, 591, 592, "vhe_sh_a", 1},
    {7, kAppend, 2186, 2187, 591, 592, "vhe_sh_a", 2},
    {7, kAppend, 2188, 2189, 591, 592, "vhe_sk_i", 0},
    {7, kAppend, 2190, 2191, 591, 592, "vhe_sk_i", 1},
    // Christie
    {20, kAppend, 2192, 2193, 557, 558, "vcr_on_u", 0},
    {20, kAppend, 2194, 2195, 557, 558, "vcr_on_u", 1},
    {20, kAppend, 2196, 2197, 557, 558, "vcr_on_u", 2},
    {20, kAppend, 2198, 2199, 557, 558, "vcr_on_u", 3},
    {20, kAppend, 2200, 2201, 557, 558, "vcr_on_u", 4},
    {20, kAppend, 2202, 2203, 557, 558, "vcr_sk_l", 0},
    {20, kAppend, 2204, 2205, 557, 558, "vcr_sk_l", 1},
    // Leifang
    {12, kAppend, 2206, 2207, 517, 518, "vle_tk_d", 0},
    {12, kAppend, 2208, 2209, 517, 518, "vle_tk_d", 1},
    {12, kAppend, 2210, 2211, 517, 518, "vle_tk_d", 2},
    // Tina: the head is in the body
    {1, kAppend, 2212, 2213, kNoPart, kNoPart, "vtn_on_s", 0},
    {1, kAppend, 2214, 2215, kNoPart, kNoPart, "vtn_on_s", 1},
    {1, kAppend, 2216, 2217, kNoPart, kNoPart, "vtn_on_s", 2},
    {1, kAppend, 2218, 2219, kNoPart, kNoPart, "vtn_on_s", 3},
    {1, kAppend, 2220, 2221, kNoPart, kNoPart, "vtn_on_s", 4},
    {1, kAppend, 2222, 2223, kNoPart, kNoPart, "vtn_sk_j", 0},
    {1, kAppend, 2224, 2225, kNoPart, kNoPart, "vtn_sk_j", 1},
    // Wave 3 suits (files 2226-2263): final 19 variants across 6 designs (339 swimsuits total).
    // Kasumi
    {5, kAppend, 2226, 2227, 509, 510, "vks_hn_d", 0},
    {5, kAppend, 2228, 2229, 509, 510, "vks_hn_d", 1},
    {5, kAppend, 2230, 2231, 509, 510, "vks_hn_d", 2},
    // Hitomi
    {21, kAppend, 2232, 2233, 559, 560, "vht_hn_e", 0},
    {21, kAppend, 2234, 2235, 559, 560, "vht_hn_e", 1},
    {21, kAppend, 2236, 2237, 559, 560, "vht_hn_e", 2},
    {21, kAppend, 2238, 2239, 559, 560, "vht_sk_b", 0},
    {21, kAppend, 2240, 2241, 559, 560, "vht_sk_b", 1},
    {21, kAppend, 2242, 2243, 559, 560, "vht_sk_b", 2},
    {21, kAppend, 2244, 2245, 559, 560, "vht_sk_g", 0},
    {21, kAppend, 2246, 2247, 559, 560, "vht_sk_g", 1},
    {21, kAppend, 2248, 2249, 559, 560, "vht_sk_g", 2},
    {21, kAppend, 2250, 2251, 559, 560, "vht_sk_g", 3},
    // Leifang
    {12, kAppend, 2252, 2253, 517, 518, "vle_hn_f", 0},
    {12, kAppend, 2254, 2255, 517, 518, "vle_hn_f", 1},
    {12, kAppend, 2256, 2257, 517, 518, "vle_hn_f", 2},
    {12, kAppend, 2258, 2259, 517, 518, "vle_on_f", 0},
    {12, kAppend, 2260, 2261, 517, 518, "vle_on_f", 1},
    {12, kAppend, 2262, 2263, 517, 518, "vle_on_f", 2},
    // Wave 4 suits (files 2264-2319): the Chinese dress (5 colours) and the sailor uniform (2) of the girls who wear another
    // girl's file. DOAX2 keeps each as ONE shop item with five files, one per body type (items 228-232 and 203-204 of its item
    // table): Kasumi and Ayane share vks_on_p / vks_sk_f, Helena and Lisa vhe_on_r / vhe_sk_i, Lei Fang, Hitomi and Kokoro
    // vle_on_i / vht_sk_k; Tina and Christie have their own. The tag keeps their file names apart from the owner's.
    // Ayane
    {13, kAppend, 2264, 2265, 543, 544, "vks_on_p", 0, "vay"},
    {13, kAppend, 2266, 2267, 543, 544, "vks_on_p", 1, "vay"},
    {13, kAppend, 2268, 2269, 543, 544, "vks_on_p", 2, "vay"},
    {13, kAppend, 2270, 2271, 543, 544, "vks_on_p", 3, "vay"},
    {13, kAppend, 2272, 2273, 543, 544, "vks_on_p", 4, "vay"},
    {13, kAppend, 2274, 2275, 543, 544, "vks_sk_f", 0, "vay"},
    {13, kAppend, 2276, 2277, 543, 544, "vks_sk_f", 1, "vay"},
    // Hitomi
    {21, kAppend, 2278, 2279, 559, 560, "vle_on_i", 0, "vht"},
    {21, kAppend, 2280, 2281, 559, 560, "vle_on_i", 1, "vht"},
    {21, kAppend, 2282, 2283, 559, 560, "vle_on_i", 2, "vht"},
    {21, kAppend, 2284, 2285, 559, 560, "vle_on_i", 3, "vht"},
    {21, kAppend, 2286, 2287, 559, 560, "vle_on_i", 4, "vht"},
    // Kokoro
    {10, kAppend, 2288, 2289, 569, 570, "vle_on_i", 0, "vco"},
    {10, kAppend, 2290, 2291, 569, 570, "vle_on_i", 1, "vco"},
    {10, kAppend, 2292, 2293, 569, 570, "vle_on_i", 2, "vco"},
    {10, kAppend, 2294, 2295, 569, 570, "vle_on_i", 3, "vco"},
    {10, kAppend, 2296, 2297, 569, 570, "vle_on_i", 4, "vco"},
    {10, kAppend, 2298, 2299, 569, 570, "vht_sk_k", 0, "vco"},
    {10, kAppend, 2300, 2301, 569, 570, "vht_sk_k", 1, "vco"},
    // Lisa
    {15, kAppend, 2302, 2303, 545, 546, "vhe_on_r", 0, "vls"},
    {15, kAppend, 2304, 2305, 545, 546, "vhe_on_r", 1, "vls"},
    {15, kAppend, 2306, 2307, 545, 546, "vhe_on_r", 2, "vls"},
    {15, kAppend, 2308, 2309, 545, 546, "vhe_on_r", 3, "vls"},
    {15, kAppend, 2310, 2311, 545, 546, "vhe_on_r", 4, "vls"},
    {15, kAppend, 2312, 2313, 545, 546, "vhe_sk_i", 0, "vls"},
    {15, kAppend, 2314, 2315, 545, 546, "vhe_sk_i", 1, "vls"},
    // Leifang
    {12, kAppend, 2316, 2317, 517, 518, "vht_sk_k", 0, "vle"},
    {12, kAppend, 2318, 2319, 517, 518, "vht_sk_k", 1, "vle"},
};

// The seven copies of another girl's suit that imports before proto-4c hold (the user's rule, 2026-12-23: a girl shows only
// the suits she has in DOAX2). An old import's manifest still names them; both costume lists leave them out.
struct Retired {
  uint8_t character;
  const char* design;
  int colour;
};
inline constexpr Retired kRetired[] = {
    {21, "vks_wi_b", 0},  // Hitomi in Kasumi's
    {10, "vhe_on_c", 0},  // Kokoro in Helena's
    {10, "vhe_on_l", 0},  // Kokoro in Helena's
    {1, "vls_on_b", 1},   // Tina in Lisa's
    {5, "vle_hn_a", 0},   // Kasumi in Lei Fang's
    {15, "vay_wi_c", 1},  // Lisa in Ayane's
    {20, "vtn_on_m", 1},  // Christie in Tina's
};
constexpr bool IsRetired(uint32_t character, std::string_view design, int colour) {
  for (const Retired& r : kRetired) {
    if (r.character == character && r.design == design && r.colour == colour) return true;
  }
  return false;
}

// Where a design stands in its girl's DOAX2 list (the user's order, 2026-12-23): her swimsuits in their own order, then her
// animal suit (the DOAX2 suit with ears: every girl has exactly one), then the Chinese dress, then the sailor uniform.
// Lists sort by it stably, so equal classes keep the order the rows give them.
enum class ListClass : uint8_t { kSwimsuit, kAnimal, kChineseDress, kSailor };
constexpr ListClass ListClassOf(std::string_view design) {
  // The nine "cs" suits with an animal's ears (Kasumi's rabbit, Hitomi's bear, Lei Fang's panda, ...). vco_cs_j, Kokoro's
  // white top and brown shorts, shares the letters and is no animal suit; nor is Tina's bunny-girl suit, vtn_on_m.
  for (const char* d : {"vks_cs_a", "vay_cs_b", "vht_cs_f", "vco_cs_i", "vhe_cs_d", "vls_cs_h", "vcr_cs_g", "vle_cs_c",
                        "vtn_cs_e"}) {
    if (design == d) return ListClass::kAnimal;
  }
  for (const char* d : {"vks_on_p", "vle_on_i", "vhe_on_r", "vtn_on_s", "vcr_on_u"}) {
    if (design == d) return ListClass::kChineseDress;
  }
  for (const char* d : {"vks_sk_f", "vht_sk_k", "vhe_sk_i", "vtn_sk_j", "vcr_sk_l"}) {
    if (design == d) return ListClass::kSailor;
  }
  return ListClass::kSwimsuit;
}

inline bool MatchesFileName(std::string_view name, std::string_view design, int colour, const char* file_tag,
                            std::string_view ext) {
  char col_buf[16];
  const auto [end, ec] = std::to_chars(col_buf, col_buf + sizeof(col_buf), colour);
  if (ec != std::errc()) return false;
  const std::string_view col(col_buf, size_t(end - col_buf));
  const std::string_view tag = (file_tag && file_tag[0] != '\0') ? std::string_view(file_tag) : std::string_view();
  const size_t expected = design.size() + 1 + col.size() + (tag.empty() ? 0 : 1 + tag.size()) + ext.size();
  if (name.size() != expected) return false;
  size_t pos = 0;
  auto consume = [&](std::string_view part) {
    if (name.substr(pos, part.size()) != part) return false;
    pos += part.size();
    return true;
  };
  if (!consume(design)) return false;
  if (name[pos++] != '_') return false;
  if (!consume(col)) return false;
  if (!tag.empty()) {
    if (name[pos++] != '_') return false;
    if (!consume(tag)) return false;
  }
  return consume(ext);
}

}  // namespace picks

// The table as suits: file names as the importer writes them, sizes and hashes unknown (0 and empty, which every budget allows).
inline std::vector<Suit> PickSuits() {
  std::vector<Suit> out;
  out.reserve(std::size(picks::kRows));
  for (const picks::Row& r : picks::kRows) {
    Suit s;
    s.character = r.character;
    s.own_model = r.own_model;
    s.body_tpr = r.body_tpr;
    s.body_cat = r.body_cat;
    s.part_tpr = r.part_tpr;
    s.part_cat = r.part_cat;
    s.design = r.design;
    s.colour = r.colour;
    std::string stem = s.design + "_" + std::to_string(s.colour);
    if (r.file_tag && r.file_tag[0] != '\0') {
      stem += '_';
      stem += r.file_tag;
    }
    s.tpr.name = stem + ".tpr";
    s.cat.name = stem + ".cat";
    out.push_back(std::move(s));
  }
  return out;
}

// Whether a manifest's suit is that pick: every number and name the tables use, and the file names. Sizes and hashes are the
// import's own.
inline bool IsPick(const Suit& s) {
  for (const picks::Row& r : picks::kRows) {
    if (s.character == r.character && s.own_model == r.own_model && s.body_tpr == r.body_tpr &&
        s.body_cat == r.body_cat && s.part_tpr == r.part_tpr && s.part_cat == r.part_cat && s.colour == r.colour &&
        s.design == r.design && picks::MatchesFileName(s.tpr.name, r.design, r.colour, r.file_tag, ".tpr") &&
        picks::MatchesFileName(s.cat.name, r.design, r.colour, r.file_tag, ".cat")) {
      return true;
    }
  }
  return false;
}

}  // namespace doa4::suits
